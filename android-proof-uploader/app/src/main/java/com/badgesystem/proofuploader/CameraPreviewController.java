package com.badgesystem.proofuploader;

import android.annotation.SuppressLint;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.ImageFormat;
import android.graphics.Matrix;
import android.graphics.Rect;
import android.graphics.SurfaceTexture;
import android.graphics.YuvImage;
import android.hardware.camera2.CameraAccessException;
import android.hardware.camera2.CameraCaptureSession;
import android.hardware.camera2.CameraCharacteristics;
import android.hardware.camera2.CameraDevice;
import android.hardware.camera2.CameraManager;
import android.hardware.camera2.CaptureRequest;
import android.hardware.camera2.params.StreamConfigurationMap;
import android.media.Image;
import android.media.ImageReader;
import android.os.Handler;
import android.os.HandlerThread;
import android.util.Size;
import android.view.Surface;
import android.view.TextureView;
import android.view.WindowManager;

import java.io.ByteArrayOutputStream;
import java.nio.ByteBuffer;
import java.util.Arrays;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/**
 * 原生 Camera2 预览与抓帧控制器：支持前后置摄像头切换、圆框自拍镜像预览、
 * 以及按尺寸与体积限制压缩 JPEG（用于人脸多帧比对和证明拍照）。
 */
public final class CameraPreviewController {
    public interface Listener {
        void onCameraReady();
        void onCameraError(String message);
    }

    private final Context context;
    private final CameraManager manager;
    private HandlerThread thread;
    private Handler handler;

    private CameraDevice cameraDevice;
    private CameraCaptureSession captureSession;
    private ImageReader imageReader;
    private TextureView activeView;
    private boolean frontFacing = true;
    private int sensorOrientation = 0;
    private Size previewSize = new Size(1280, 720);

    private final Object frameLock = new Object();
    private byte[] latestNv21;
    private int latestWidth;
    private int latestHeight;
    private long latestTimestampMs;
    private Listener listener;

    public CameraPreviewController(Context context) {
        this.context = context.getApplicationContext();
        this.manager = (CameraManager) this.context.getSystemService(Context.CAMERA_SERVICE);
    }

    public void setListener(Listener listener) {
        this.listener = listener;
    }

    public void start(TextureView textureView, boolean front) {
        stop();
        this.activeView = textureView;
        this.frontFacing = front;

        thread = new HandlerThread("BadgeCamera2");
        thread.start();
        handler = new Handler(thread.getLooper());

        if (textureView.isAvailable()) {
            openCameraInternal(textureView.getSurfaceTexture(), textureView.getWidth(), textureView.getHeight());
        } else {
            textureView.setSurfaceTextureListener(new TextureView.SurfaceTextureListener() {
                @Override
                public void onSurfaceTextureAvailable(SurfaceTexture surface, int width, int height) {
                    if (activeView == textureView) {
                        openCameraInternal(surface, width, height);
                    }
                }

                @Override
                public void onSurfaceTextureSizeChanged(SurfaceTexture surface, int width, int height) {
                    if (activeView == textureView) {
                        configureTransform(width, height);
                    }
                }

                @Override
                public boolean onSurfaceTextureDestroyed(SurfaceTexture surface) {
                    return true;
                }

                @Override
                public void onSurfaceTextureUpdated(SurfaceTexture surface) {
                }
            });
        }
    }

    public void stop() {
        synchronized (frameLock) {
            latestNv21 = null;
            latestWidth = 0;
            latestHeight = 0;
            latestTimestampMs = 0;
        }
        if (captureSession != null) {
            try {
                captureSession.close();
            } catch (Exception ignored) {
            }
            captureSession = null;
        }
        if (cameraDevice != null) {
            try {
                cameraDevice.close();
            } catch (Exception ignored) {
            }
            cameraDevice = null;
        }
        if (imageReader != null) {
            try {
                imageReader.close();
            } catch (Exception ignored) {
            }
            imageReader = null;
        }
        if (thread != null) {
            thread.quitSafely();
            try {
                thread.join(500);
            } catch (InterruptedException ignored) {
            }
            thread = null;
            handler = null;
        }
        activeView = null;
    }

    @SuppressLint("MissingPermission")
    private void openCameraInternal(SurfaceTexture surfaceTexture, int viewWidth, int viewHeight) {
        try {
            String cameraId = chooseCameraId(frontFacing);
            if (cameraId == null) {
                notifyError(frontFacing ? "未找到前置摄像头" : "未找到后置摄像头");
                return;
            }
            CameraCharacteristics chars = manager.getCameraCharacteristics(cameraId);
            Integer orient = chars.get(CameraCharacteristics.SENSOR_ORIENTATION);
            sensorOrientation = orient == null ? 0 : orient;
            StreamConfigurationMap map = chars.get(CameraCharacteristics.SCALER_STREAM_CONFIGURATION_MAP);
            if (map == null) {
                notifyError("摄像头不支持视频流");
                return;
            }
            previewSize = chooseBestSize(map.getOutputSizes(SurfaceTexture.class));
            Size yuvSize = chooseBestSize(map.getOutputSizes(ImageFormat.YUV_420_888));

            imageReader = ImageReader.newInstance(yuvSize.getWidth(), yuvSize.getHeight(), ImageFormat.YUV_420_888, 2);
            imageReader.setOnImageAvailableListener(reader -> {
                try (Image image = reader.acquireLatestImage()) {
                    if (image == null) return;
                    byte[] nv21 = yuv420ToNv21(image);
                    synchronized (frameLock) {
                        latestNv21 = nv21;
                        latestWidth = image.getWidth();
                        latestHeight = image.getHeight();
                        latestTimestampMs = System.currentTimeMillis();
                        frameLock.notifyAll();
                    }
                } catch (Exception ignored) {
                }
            }, handler);

            if (activeView != null) {
                activeView.post(() -> configureTransform(viewWidth, viewHeight));
            }

            manager.openCamera(cameraId, new CameraDevice.StateCallback() {
                @Override
                public void onOpened(CameraDevice camera) {
                    cameraDevice = camera;
                    createPreviewSession(surfaceTexture);
                }

                @Override
                public void onDisconnected(CameraDevice camera) {
                    camera.close();
                    if (cameraDevice == camera) cameraDevice = null;
                }

                @Override
                public void onError(CameraDevice camera, int error) {
                    camera.close();
                    if (cameraDevice == camera) cameraDevice = null;
                    notifyError("无法打开摄像头（错误码 " + error + "）");
                }
            }, handler);
        } catch (CameraAccessException | SecurityException e) {
            notifyError("无法打开摄像头，请检查应用权限");
        } catch (Exception e) {
            notifyError("摄像头初始化失败：" + e.getMessage());
        }
    }

    private void createPreviewSession(SurfaceTexture surfaceTexture) {
        if (cameraDevice == null || imageReader == null) return;
        try {
            surfaceTexture.setDefaultBufferSize(previewSize.getWidth(), previewSize.getHeight());
            Surface previewSurface = new Surface(surfaceTexture);
            Surface readerSurface = imageReader.getSurface();

            CaptureRequest.Builder builder = cameraDevice.createCaptureRequest(CameraDevice.TEMPLATE_PREVIEW);
            builder.addTarget(previewSurface);
            builder.addTarget(readerSurface);
            builder.set(CaptureRequest.CONTROL_AF_MODE, CaptureRequest.CONTROL_AF_MODE_CONTINUOUS_PICTURE);
            builder.set(CaptureRequest.CONTROL_AE_MODE, CaptureRequest.CONTROL_AE_MODE_ON);

            cameraDevice.createCaptureSession(Arrays.asList(previewSurface, readerSurface),
                new CameraCaptureSession.StateCallback() {
                    @Override
                    public void onConfigured(CameraCaptureSession session) {
                        if (cameraDevice == null) return;
                        captureSession = session;
                        try {
                            session.setRepeatingRequest(builder.build(), null, handler);
                            if (listener != null) listener.onCameraReady();
                        } catch (CameraAccessException e) {
                            notifyError("摄像头预览启动失败");
                        }
                    }

                    @Override
                    public void onConfigureFailed(CameraCaptureSession session) {
                        notifyError("摄像头配置失败");
                    }
                }, handler);
        } catch (Exception e) {
            notifyError("摄像头会话创建失败");
        }
    }

    private String chooseCameraId(boolean wantFront) throws CameraAccessException {
        int target = wantFront ? CameraCharacteristics.LENS_FACING_FRONT : CameraCharacteristics.LENS_FACING_BACK;
        for (String id : manager.getCameraIdList()) {
            CameraCharacteristics c = manager.getCameraCharacteristics(id);
            Integer facing = c.get(CameraCharacteristics.LENS_FACING);
            if (facing != null && facing == target) return id;
        }
        String[] all = manager.getCameraIdList();
        return all.length > 0 ? all[0] : null;
    }

    private Size chooseBestSize(Size[] choices) {
        if (choices == null || choices.length == 0) return new Size(1280, 720);
        Size best = choices[0];
        int bestDiff = Integer.MAX_VALUE;
        for (Size s : choices) {
            int maxDim = Math.max(s.getWidth(), s.getHeight());
            int minDim = Math.min(s.getWidth(), s.getHeight());
            if (maxDim >= 640 && maxDim <= 1600 && minDim >= 480) {
                int diff = Math.abs(maxDim - 1280) + Math.abs(minDim - 720);
                if (diff < bestDiff) {
                    bestDiff = diff;
                    best = s;
                }
            }
        }
        return best;
    }

    private void configureTransform(int viewWidth, int viewHeight) {
        TextureView tv = activeView;
        if (tv == null || viewWidth <= 0 || viewHeight <= 0) return;

        int rotation = ((WindowManager) context.getSystemService(Context.WINDOW_SERVICE))
            .getDefaultDisplay().getRotation();
        int displayDegrees = rotation * 90;
        boolean swapped = (sensorOrientation % 180) != (displayDegrees % 180);

        float bufW = swapped ? previewSize.getHeight() : previewSize.getWidth();
        float bufH = swapped ? previewSize.getWidth() : previewSize.getHeight();
        float scale = Math.max(viewWidth / bufW, viewHeight / bufH);

        Matrix matrix = new Matrix();
        float cx = viewWidth / 2f;
        float cy = viewHeight / 2f;

        if (rotation == Surface.ROTATION_90 || rotation == Surface.ROTATION_270) {
            matrix.postRotate(90f * (rotation - 2), cx, cy);
        } else if (rotation == Surface.ROTATION_180) {
            matrix.postRotate(180f, cx, cy);
        }

        float sx = (bufW * scale) / viewWidth;
        float sy = (bufH * scale) / viewHeight;
        // Android Camera2 SurfaceTexture 对前置摄像头已默认镜像，直接正向缩放即可保持自然镜面效果
        matrix.postScale(sx, sy, cx, cy);
        tv.setTransform(matrix);
    }

    public byte[] captureJpeg(boolean squareCrop, int maxSidePx, int maxBytes) {
        byte[] nv21;
        int width;
        int height;
        synchronized (frameLock) {
            long deadline = System.currentTimeMillis() + 1500;
            while (latestNv21 == null && System.currentTimeMillis() < deadline) {
                try {
                    frameLock.wait(200);
                } catch (InterruptedException ignored) {
                    return null;
                }
            }
            if (latestNv21 == null) return null;
            nv21 = latestNv21;
            width = latestWidth;
            height = latestHeight;
        }

        YuvImage yuv = new YuvImage(nv21, ImageFormat.NV21, width, height, null);
        ByteArrayOutputStream rawJpg = new ByteArrayOutputStream();
        yuv.compressToJpeg(new Rect(0, 0, width, height), 92, rawJpg);
        byte[] decodedBytes = rawJpg.toByteArray();
        Bitmap bitmap = BitmapFactory.decodeByteArray(decodedBytes, 0, decodedBytes.length);
        if (bitmap == null) return null;

        int rotationDegrees = computeImageRotation();
        if (rotationDegrees != 0) {
            Matrix m = new Matrix();
            m.postRotate(rotationDegrees);
            Bitmap rotated = Bitmap.createBitmap(bitmap, 0, 0, bitmap.getWidth(), bitmap.getHeight(), m, true);
            bitmap.recycle();
            bitmap = rotated;
        }

        if (squareCrop) {
            int side = Math.min(bitmap.getWidth(), bitmap.getHeight());
            int x = (bitmap.getWidth() - side) / 2;
            int y = (bitmap.getHeight() - side) / 2;
            Bitmap cropped = Bitmap.createBitmap(bitmap, x, y, side, side);
            if (cropped != bitmap) bitmap.recycle();
            bitmap = cropped;
        }

        int maxDim = Math.max(bitmap.getWidth(), bitmap.getHeight());
        if (maxDim > maxSidePx) {
            float scale = (float) maxSidePx / maxDim;
            int dstW = Math.max(1, Math.round(bitmap.getWidth() * scale));
            int dstH = Math.max(1, Math.round(bitmap.getHeight() * scale));
            Bitmap scaled = Bitmap.createScaledBitmap(bitmap, dstW, dstH, true);
            if (scaled != bitmap) bitmap.recycle();
            bitmap = scaled;
        }

        int[] qualities = {86, 74, 62, 50, 38};
        byte[] result = null;
        for (int q : qualities) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            bitmap.compress(Bitmap.CompressFormat.JPEG, q, out);
            byte[] candidate = out.toByteArray();
            if (candidate.length <= maxBytes) {
                result = candidate;
                break;
            }
        }
        bitmap.recycle();
        return result;
    }

    private int computeImageRotation() {
        int rotation = ((WindowManager) context.getSystemService(Context.WINDOW_SERVICE))
            .getDefaultDisplay().getRotation();
        int displayDegrees = rotation * 90;
        if (frontFacing) {
            return (sensorOrientation + displayDegrees) % 360;
        }
        return (sensorOrientation - displayDegrees + 360) % 360;
    }

    private static byte[] yuv420ToNv21(Image image) {
        int width = image.getWidth();
        int height = image.getHeight();
        Image.Plane[] planes = image.getPlanes();
        byte[] out = new byte[width * height * 3 / 2];

        ByteBuffer yBuf = planes[0].getBuffer();
        int yRowStride = planes[0].getRowStride();
        int yPixelStride = planes[0].getPixelStride();
        int pos = 0;
        for (int row = 0; row < height; row++) {
            int rowStart = row * yRowStride;
            if (yPixelStride == 1) {
                yBuf.position(rowStart);
                yBuf.get(out, pos, width);
                pos += width;
            } else {
                for (int col = 0; col < width; col++) {
                    out[pos++] = yBuf.get(rowStart + col * yPixelStride);
                }
            }
        }

        ByteBuffer uBuf = planes[1].getBuffer();
        ByteBuffer vBuf = planes[2].getBuffer();
        int uvRowStride = planes[1].getRowStride();
        int uvPixelStride = planes[1].getPixelStride();
        int uvHeight = height / 2;
        int uvWidth = width / 2;
        for (int row = 0; row < uvHeight; row++) {
            int rowStart = row * uvRowStride;
            for (int col = 0; col < uvWidth; col++) {
                int idx = rowStart + col * uvPixelStride;
                out[pos++] = vBuf.get(idx);
                out[pos++] = uBuf.get(idx);
            }
        }
        return out;
    }

    private void notifyError(String message) {
        if (listener != null) listener.onCameraError(message);
    }
}
