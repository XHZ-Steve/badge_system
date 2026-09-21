package com.badgesystem.proofuploader;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ContentValues;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.ImageDecoder;
import android.net.Uri;
import android.os.Bundle;
import android.provider.MediaStore;
import android.util.Base64;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.TextView;

import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.HttpURLConnection;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Enumeration;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity {
    private static final int REQUEST_PICK = 1001;
    private static final int REQUEST_CAMERA = 1002;

    private static final class Listener {
        final String id, name, host, token;
        final int port;
        Listener(String id, String name, String host, int port, String token) {
            this.id = id; this.name = name; this.host = host; this.port = port; this.token = token;
        }
    }

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private TextView statusText;
    private TextView clientText;
    private ImageView previewImage;
    private Button uploadButton;
    private Listener selectedListener;
    private Uri selectedImage;
    private Uri cameraUri;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        setContentView(R.layout.activity_main);
        statusText = findViewById(R.id.statusText);
        clientText = findViewById(R.id.clientText);
        previewImage = findViewById(R.id.previewImage);
        uploadButton = findViewById(R.id.uploadButton);
        findViewById(R.id.discoverButton).setOnClickListener(v -> discover());
        findViewById(R.id.galleryButton).setOnClickListener(v -> chooseImage());
        findViewById(R.id.cameraButton).setOnClickListener(v -> takePhoto());
        uploadButton.setOnClickListener(v -> upload());
        discover();
    }

    private void discover() {
        selectedListener = null;
        updateUploadEnabled();
        statusText.setText("正在查找登记端…");
        clientText.setText("请确保手机和登记端位于同一局域网");
        worker.execute(() -> {
            LinkedHashMap<String, Listener> found = new LinkedHashMap<>();
            try (DatagramSocket socket = new DatagramSocket()) {
                socket.setBroadcast(true);
                socket.setSoTimeout(350);
                byte[] request = "BADGE_PROOF_DISCOVER_V1".getBytes(StandardCharsets.UTF_8);
                for (InetAddress address : broadcastAddresses())
                    socket.send(new DatagramPacket(request, request.length, address, 17893));
                long deadline = System.currentTimeMillis() + 1800;
                while (System.currentTimeMillis() < deadline) {
                    try {
                        byte[] bytes = new byte[2048];
                        DatagramPacket packet = new DatagramPacket(bytes, bytes.length);
                        socket.receive(packet);
                        JSONObject json = new JSONObject(new String(packet.getData(), 0,
                            packet.getLength(), StandardCharsets.UTF_8));
                        if (!"badge-proof-listener".equals(json.optString("type"))) continue;
                        Listener listener = new Listener(json.optString("id"),
                            json.optString("name", "登记端"), packet.getAddress().getHostAddress(),
                            json.optInt("port"), json.optString("token"));
                        if (listener.port > 0 && listener.port <= 65535 && !listener.token.isEmpty()) {
                            String key = listener.id.isEmpty()
                                ? listener.host + ':' + listener.port : listener.id;
                            found.put(key, listener);
                        }
                    } catch (SocketTimeoutException ignored) {
                        // 短超时仅用于重新检查总发现窗口。
                    }
                }
            } catch (Exception error) {
                runOnUiThread(() -> {
                    statusText.setText("查找失败");
                    clientText.setText(messageOf(error));
                });
                return;
            }
            List<Listener> listeners = new ArrayList<>(found.values());
            runOnUiThread(() -> presentListeners(listeners));
        });
    }

    private Set<InetAddress> broadcastAddresses() throws Exception {
        Set<InetAddress> addresses = new LinkedHashSet<>();
        addresses.add(InetAddress.getByName("255.255.255.255"));
        Enumeration<NetworkInterface> interfaces = NetworkInterface.getNetworkInterfaces();
        for (NetworkInterface network : Collections.list(interfaces)) {
            if (!network.isUp() || network.isLoopback()) continue;
            for (InterfaceAddress entry : network.getInterfaceAddresses()) {
                if (entry.getAddress() instanceof Inet4Address && entry.getBroadcast() != null)
                    addresses.add(entry.getBroadcast());
            }
        }
        return addresses;
    }

    private void presentListeners(List<Listener> listeners) {
        if (listeners.isEmpty()) {
            statusText.setText("未找到登记端");
            clientText.setText("请确认登记端已打开，并允许其通过防火墙");
        } else if (listeners.size() == 1) {
            connectListener(listeners.get(0));
        } else {
            statusText.setText("发现多个登记端");
            clientText.setText("请选择要上传到的登记端");
            String[] labels = new String[listeners.size()];
            for (int i = 0; i < listeners.size(); ++i) {
                Listener item = listeners.get(i);
                labels[i] = item.name + "  ·  " + item.host + ':' + item.port;
            }
            new AlertDialog.Builder(this).setTitle("选择登记端").setItems(labels,
                (dialog, which) -> connectListener(listeners.get(which)))
                .setNegativeButton("取消", null).show();
        }
    }

    private void connectListener(Listener listener) {
        statusText.setText("正在连接 " + listener.name + "…");
        worker.execute(() -> {
            boolean ok = false;
            HttpURLConnection connection = null;
            try {
                connection = (HttpURLConnection) new URL("http://" + listener.host + ':'
                    + listener.port + "/v1/ping").openConnection();
                connection.setConnectTimeout(1600);
                connection.setReadTimeout(1600);
                connection.setRequestMethod("GET");
                ok = connection.getResponseCode() == 200;
            } catch (Exception ignored) {
            } finally {
                if (connection != null) connection.disconnect();
            }
            boolean connected = ok;
            runOnUiThread(() -> {
                if (connected) {
                    selectedListener = listener;
                    statusText.setText("已连接");
                    clientText.setText(listener.name + "  ·  " + listener.host + ':' + listener.port);
                } else {
                    selectedListener = null;
                    statusText.setText("连接失败");
                    clientText.setText("登记端可能已经关闭，请重新查找");
                }
                updateUploadEnabled();
            });
        });
    }

    private void chooseImage() {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("image/*");
        startActivityForResult(intent, REQUEST_PICK);
    }

    private void takePhoto() {
        ContentValues values = new ContentValues();
        values.put(MediaStore.Images.Media.DISPLAY_NAME, "proof-" + System.currentTimeMillis() + ".jpg");
        values.put(MediaStore.Images.Media.MIME_TYPE, "image/jpeg");
        values.put(MediaStore.Images.Media.RELATIVE_PATH, "Pictures/BadgeProof");
        cameraUri = getContentResolver().insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values);
        if (cameraUri == null) {
            statusText.setText("无法创建照片文件");
            return;
        }
        Intent intent = new Intent(MediaStore.ACTION_IMAGE_CAPTURE);
        intent.putExtra(MediaStore.EXTRA_OUTPUT, cameraUri);
        intent.addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION | Intent.FLAG_GRANT_READ_URI_PERMISSION);
        startActivityForResult(intent, REQUEST_CAMERA);
    }

    @Override @SuppressWarnings("deprecation")
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK) return;
        Uri uri = requestCode == REQUEST_PICK && data != null ? data.getData()
            : requestCode == REQUEST_CAMERA ? cameraUri : null;
        if (uri == null) return;
        selectedImage = uri;
        try {
            previewImage.setImageURI(uri);
            statusText.setText("照片已就绪");
        } catch (Exception error) {
            statusText.setText("无法预览所选照片");
        }
        updateUploadEnabled();
    }

    private void updateUploadEnabled() {
        uploadButton.setEnabled(selectedListener != null && selectedImage != null);
    }

    private void upload() {
        Listener listener = selectedListener;
        Uri uri = selectedImage;
        if (listener == null || uri == null) return;
        uploadButton.setEnabled(false);
        statusText.setText("正在压缩并上传…");
        worker.execute(() -> {
            String error = null;
            HttpURLConnection connection = null;
            try {
                byte[] bytes = compressImage(uri);
                connection = (HttpURLConnection) new URL("http://" + listener.host + ':'
                    + listener.port + "/v1/proof").openConnection();
                connection.setConnectTimeout(4000);
                connection.setReadTimeout(8000);
                connection.setRequestMethod("POST");
                connection.setDoOutput(true);
                connection.setFixedLengthStreamingMode(bytes.length);
                connection.setRequestProperty("Content-Type", "image/jpeg");
                connection.setRequestProperty("X-Proof-Token", listener.token);
                connection.setRequestProperty("X-Proof-Name-B64", Base64.encodeToString(
                    "手机证明照片.jpg".getBytes(StandardCharsets.UTF_8), Base64.NO_WRAP));
                connection.getOutputStream().write(bytes);
                int code = connection.getResponseCode();
                if (code < 200 || code >= 300) error = "登记端返回错误 " + code;
            } catch (Exception problem) {
                error = messageOf(problem);
            } finally {
                if (connection != null) connection.disconnect();
            }
            String uploadError = error;
            runOnUiThread(() -> {
                if (uploadError == null) {
                    statusText.setText("上传完成");
                    clientText.setText("证明图片已填入 " + listener.name + " 的当前登记表单");
                    selectedImage = null;
                } else {
                    statusText.setText("上传失败");
                    clientText.setText(uploadError);
                }
                updateUploadEnabled();
            });
        });
    }

    private byte[] compressImage(Uri uri) throws Exception {
        ImageDecoder.Source source = ImageDecoder.createSource(getContentResolver(), uri);
        Bitmap bitmap = ImageDecoder.decodeBitmap(source, (decoder, info, src) -> {
            decoder.setAllocator(ImageDecoder.ALLOCATOR_SOFTWARE);
            int longest = Math.max(info.getSize().getWidth(), info.getSize().getHeight());
            if (longest > 2400) decoder.setTargetSampleSize(Math.max(1, longest / 1800));
        });
        int longest = Math.max(bitmap.getWidth(), bitmap.getHeight());
        if (longest > 1600) {
            float scale = 1600f / longest;
            Bitmap scaled = Bitmap.createScaledBitmap(bitmap, Math.round(bitmap.getWidth() * scale),
                Math.round(bitmap.getHeight() * scale), true);
            if (scaled != bitmap) bitmap.recycle();
            bitmap = scaled;
        }
        for (int quality : new int[]{82, 74, 66, 58, 50}) {
            ByteArrayOutputStream output = new ByteArrayOutputStream();
            bitmap.compress(Bitmap.CompressFormat.JPEG, quality, output);
            if (output.size() <= 550 * 1024) {
                bitmap.recycle();
                return output.toByteArray();
            }
        }
        bitmap.recycle();
        throw new IllegalArgumentException("照片压缩后仍超过 550 KB");
    }

    private static String messageOf(Exception error) {
        return error.getLocalizedMessage() == null ? "请检查 Wi-Fi 连接" : error.getLocalizedMessage();
    }

    @Override protected void onDestroy() {
        worker.shutdownNow();
        super.onDestroy();
    }
}
