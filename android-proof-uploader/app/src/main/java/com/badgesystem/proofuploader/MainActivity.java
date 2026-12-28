package com.badgesystem.proofuploader;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.DashPathEffect;
import android.graphics.Outline;
import android.graphics.Paint;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.text.InputFilter;
import android.text.TextUtils;
import android.util.Base64;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.TextureView;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewOutlineProvider;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.AutoCompleteTextView;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Spinner;
import android.widget.TextView;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * 原生手机胸卡登记端：
 * 1) 局域网 UDP 发现 + BMG2 二进制 TCP 协议连接管理端（不走 HTTP）；
 * 2) 完整复刻网页端流程：前置圆框人脸多帧识别 -> 登记表单（原因/住宿/班级/后置证明拍照/配件计价/备注） -> 提交完成。
 */
public final class MainActivity extends Activity {
    private static final int REQ_CAMERA_FACE = 2001;
    private static final int REQ_CAMERA_PROOF = 2002;

    private static final int COLOR_BG = 0xFFEDF4EF;
    private static final int COLOR_PANEL = 0xFFFFFFFF;
    private static final int COLOR_INK = 0xFF142C23;
    private static final int COLOR_MUTED = 0xFF426156;
    private static final int COLOR_LINE = 0xFFB5C9BE;
    private static final int COLOR_ACCENT = 0xFF136849;
    private static final int COLOR_LENS = 0xFF132720;

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final ExecutorService liveWorker = Executors.newSingleThreadExecutor();
    private final LanClient lanClient = new LanClient();
    private CameraPreviewController cameraController;

    // 连接状态栏
    private TextView connStatusText;
    private Button discoverButton;

    // Step 1: 人脸识别
    private LinearLayout scanSection;
    private TextureView faceTextureView;
    private FaceBoxOverlay faceBoxOverlay;
    private TextView faceStatusText;
    private TextView faceTipsText;
    private Button identifyButton;
    private Button switchCameraButton;
    private Button liveToggleButton;
    private Button retryCameraButton;
    private boolean faceUseFrontCamera = true;
    private volatile boolean liveEnabled = true;
    private volatile boolean liveLoopActive = false;

    private final class FaceBoxOverlay extends View {
        private final Paint boxPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private float[] box;
        private boolean matched;

        FaceBoxOverlay() {
            super(MainActivity.this);
            boxPaint.setStyle(Paint.Style.STROKE);
            boxPaint.setStrokeWidth(dp(3));
        }

        void updateBox(float[] normalizedBox, boolean isMatched) {
            this.box = normalizedBox;
            this.matched = isMatched;
            invalidate();
        }

        void clear() {
            this.box = null;
            this.matched = false;
            invalidate();
        }

        @Override
        protected void onDraw(Canvas canvas) {
            if (box == null || box.length != 4) return;
            boxPaint.setColor(matched ? 0xFF48DF9A : 0xFF62BFFF);
            float w = getWidth();
            float h = getHeight();
            float left = (faceUseFrontCamera ? (1f - box[0] - box[2]) : box[0]) * w;
            float top = box[1] * h;
            float right = (faceUseFrontCamera ? (1f - box[0]) : (box[0] + box[2])) * w;
            float bottom = (box[1] + box[3]) * h;
            canvas.drawRoundRect(left, top, right, bottom, dp(8), dp(8), boxPaint);
        }
    }

    // Step 2: 登记表单
    private LinearLayout formSection;
    private TextView personNameText;
    private TextView personClassText;
    private Spinner reasonSpinner;
    private LinearLayout boardingRow;
    private Spinner boardingSpinner;
    private LinearLayout classRow;
    private AutoCompleteTextView newClassInput;
    private LinearLayout proofRow;
    private Button proofOpenButton;
    private TextureView proofTextureView;
    private Button proofCaptureButton;
    private ImageView proofPreviewImage;
    private CheckBox cardCheck;
    private CheckBox shellCheck;
    private CheckBox ropeCheck;
    private CheckBox photoCheck;
    private EditText noteInput;
    private TextView totalText;
    private Button submitButton;
    private TextView resultText;

    // Step 3: 完成
    private LinearLayout doneSection;
    private TextView doneMessageText;

    // 会话状态
    private boolean serverConnected = false;
    private boolean faceCameraReady = false;
    private boolean identifying = false;
    private String authToken;
    private byte[] proofBytes;
    private int cardPriceCents = 0;
    private int shellPriceCents = 0;
    private int ropePriceCents = 0;
    private int photoPriceCents = 0;
    private final List<String> classOptions = new ArrayList<>();

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        cameraController = new CameraPreviewController(this);
        buildUi();
        discoverServers();
        openFaceCamera();
    }

    private void buildUi() {
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(COLOR_BG);
        scroll.setFillViewport(true);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        int pad = dp(18);
        root.setPadding(pad, dp(28), pad, dp(28));
        scroll.addView(root, new ViewGroup.LayoutParams(-1, -2));

        // 顶部连接卡片
        LinearLayout connBar = makeCard();
        connBar.setOrientation(LinearLayout.HORIZONTAL);
        connBar.setGravity(Gravity.CENTER_VERTICAL);
        connBar.setPadding(dp(14), dp(10), dp(14), dp(10));

        connStatusText = new TextView(this);
        connStatusText.setText("正在查找电脑管理端…");
        connStatusText.setTextColor(COLOR_INK);
        connStatusText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        connBar.addView(connStatusText, new LinearLayout.LayoutParams(0, -2, 1f));

        discoverButton = makeSecondaryButton("重新连接");
        discoverButton.setMinimumHeight(dp(36));
        discoverButton.setPadding(dp(12), dp(4), dp(12), dp(4));
        discoverButton.setOnClickListener(v -> discoverServers());
        LinearLayout.LayoutParams discLp = new LinearLayout.LayoutParams(-2, -2);
        discLp.leftMargin = dp(8);
        connBar.addView(discoverButton, discLp);

        LinearLayout.LayoutParams barLp = new LinearLayout.LayoutParams(-1, -2);
        barLp.bottomMargin = dp(16);
        root.addView(connBar, barLp);

        buildScanSection(root);
        buildFormSection(root);
        buildDoneSection(root);

        setContentView(scroll);
    }

    private void buildScanSection(LinearLayout root) {
        scanSection = new LinearLayout(this);
        scanSection.setOrientation(LinearLayout.VERTICAL);
        scanSection.setGravity(Gravity.CENTER_HORIZONTAL);

        TextView title = new TextView(this);
        title.setText("胸卡登记");
        title.setTextColor(COLOR_INK);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 28);
        title.getPaint().setFakeBoldText(true);
        title.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams titleLp = new LinearLayout.LayoutParams(-1, -2);
        titleLp.bottomMargin = dp(18);
        scanSection.addView(title, titleLp);

        int lensSize = dp(264);
        FrameLayout lensFrame = new FrameLayout(this);
        GradientDrawable lensRing = new GradientDrawable();
        lensRing.setShape(GradientDrawable.OVAL);
        lensRing.setColor(COLOR_LENS);
        lensRing.setStroke(dp(4), COLOR_LINE);
        lensFrame.setBackground(lensRing);
        lensFrame.setPadding(dp(6), dp(6), dp(6), dp(6));

        FrameLayout innerClip = new FrameLayout(this);
        innerClip.setOutlineProvider(new ViewOutlineProvider() {
            @Override
            public void getOutline(View view, Outline outline) {
                outline.setOval(0, 0, view.getWidth(), view.getHeight());
            }
        });
        innerClip.setClipToOutline(true);

        faceTextureView = new TextureView(this);
        innerClip.addView(faceTextureView, new FrameLayout.LayoutParams(-1, -1));

        // 虚线引导圆环（对应网页 .lens::after）
        View dashedGuide = new View(this) {
            private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
            {
                paint.setStyle(Paint.Style.STROKE);
                paint.setColor(0xABFFFFFF);
                paint.setStrokeWidth(dp(1));
                paint.setPathEffect(new DashPathEffect(new float[]{dp(6), dp(5)}, 0));
            }
            @Override
            protected void onDraw(Canvas canvas) {
                float cx = getWidth() / 2f;
                float cy = getHeight() / 2f;
                float r = Math.min(cx, cy) * 0.72f;
                canvas.drawCircle(cx, cy, r, paint);
            }
        };
        innerClip.addView(dashedGuide, new FrameLayout.LayoutParams(-1, -1));
        faceBoxOverlay = new FaceBoxOverlay();
        innerClip.addView(faceBoxOverlay, new FrameLayout.LayoutParams(-1, -1));
        lensFrame.addView(innerClip, new FrameLayout.LayoutParams(-1, -1));

        LinearLayout.LayoutParams lensLp = new LinearLayout.LayoutParams(lensSize, lensSize);
        lensLp.bottomMargin = dp(18);
        scanSection.addView(lensFrame, lensLp);

        faceStatusText = new TextView(this);
        faceStatusText.setText("请将人脸放入圆框");
        faceStatusText.setTextColor(COLOR_MUTED);
        faceStatusText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        faceStatusText.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams stLp = new LinearLayout.LayoutParams(-1, -2);
        stLp.bottomMargin = dp(10);
        scanSection.addView(faceStatusText, stLp);

        faceTipsText = new TextView(this);
        faceTipsText.setText("拨开遮住眼睛的头发。眼镜反光时，面向柔和光线，或在方便时暂时摘下眼镜。");
        faceTipsText.setTextColor(COLOR_MUTED);
        faceTipsText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        faceTipsText.setGravity(Gravity.CENTER);
        faceTipsText.setVisibility(View.GONE);
        LinearLayout.LayoutParams tipLp = new LinearLayout.LayoutParams(-1, -2);
        tipLp.bottomMargin = dp(12);
        scanSection.addView(faceTipsText, tipLp);

        identifyButton = makePrimaryButton("手动识别人脸");
        identifyButton.setEnabled(false);
        identifyButton.setOnClickListener(v -> startFaceIdentification());
        LinearLayout.LayoutParams idLp = new LinearLayout.LayoutParams(-1, -2);
        idLp.bottomMargin = dp(10);
        scanSection.addView(identifyButton, idLp);

        LinearLayout controlRow = new LinearLayout(this);
        controlRow.setOrientation(LinearLayout.HORIZONTAL);

        switchCameraButton = makeSecondaryButton("切换后置镜头");
        switchCameraButton.setOnClickListener(v -> {
            faceUseFrontCamera = !faceUseFrontCamera;
            switchCameraButton.setText(faceUseFrontCamera ? "切换后置镜头" : "切换前置镜头");
            liveLoopActive = false;
            if (faceBoxOverlay != null) faceBoxOverlay.clear();
            openFaceCamera();
        });
        LinearLayout.LayoutParams swLp = new LinearLayout.LayoutParams(0, -2, 1f);
        swLp.rightMargin = dp(8);
        controlRow.addView(switchCameraButton, swLp);

        liveToggleButton = makeSecondaryButton("实时识别：开");
        liveToggleButton.setOnClickListener(v -> {
            liveEnabled = !liveEnabled;
            liveToggleButton.setText(liveEnabled ? "实时识别：开" : "实时识别：关");
            if (liveEnabled) maybeStartLiveLoop();
            else {
                liveLoopActive = false;
                if (faceBoxOverlay != null) faceBoxOverlay.clear();
            }
        });
        controlRow.addView(liveToggleButton, new LinearLayout.LayoutParams(0, -2, 1f));

        LinearLayout.LayoutParams rowLp = new LinearLayout.LayoutParams(-1, -2);
        rowLp.bottomMargin = dp(10);
        scanSection.addView(controlRow, rowLp);

        retryCameraButton = makeSecondaryButton("打开摄像头");
        retryCameraButton.setVisibility(View.GONE);
        retryCameraButton.setOnClickListener(v -> openFaceCamera());
        scanSection.addView(retryCameraButton, new LinearLayout.LayoutParams(-1, -2));

        root.addView(scanSection, new LinearLayout.LayoutParams(-1, -2));
    }

    private void buildFormSection(LinearLayout root) {
        formSection = makeCard();
        formSection.setOrientation(LinearLayout.VERTICAL);
        formSection.setVisibility(View.GONE);

        TextView title = new TextView(this);
        title.setText("登记信息");
        title.setTextColor(COLOR_INK);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        title.getPaint().setFakeBoldText(true);
        LinearLayout.LayoutParams titleLp = new LinearLayout.LayoutParams(-1, -2);
        titleLp.bottomMargin = dp(14);
        formSection.addView(title, titleLp);

        // 人员信息栏
        LinearLayout personBox = new LinearLayout(this);
        personBox.setOrientation(LinearLayout.VERTICAL);
        personBox.setPadding(0, 0, 0, dp(12));
        personNameText = new TextView(this);
        personNameText.setTextColor(COLOR_INK);
        personNameText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 21);
        personNameText.getPaint().setFakeBoldText(true);
        personBox.addView(personNameText);

        personClassText = new TextView(this);
        personClassText.setTextColor(COLOR_MUTED);
        personClassText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        personBox.addView(personClassText);
        formSection.addView(personBox);

        View divider = new View(this);
        divider.setBackgroundColor(COLOR_LINE);
        LinearLayout.LayoutParams divLp = new LinearLayout.LayoutParams(-1, dp(1));
        divLp.bottomMargin = dp(14);
        formSection.addView(divider, divLp);

        // 登记原因
        formSection.addView(makeFieldLabel("登记原因"));
        reasonSpinner = makeSpinner(new String[]{"请选择", "损坏或丢失", "更改住宿/走读", "更换班级"});
        reasonSpinner.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override
            public void onItemSelected(AdapterView<?> parent, View view, int pos, long id) {
                onReasonChanged();
            }
            @Override
            public void onNothingSelected(AdapterView<?> parent) {
            }
        });
        formSection.addView(reasonSpinner, fieldMargin());

        // 变更后的住宿类型
        boardingRow = new LinearLayout(this);
        boardingRow.setOrientation(LinearLayout.VERTICAL);
        boardingRow.setVisibility(View.GONE);
        boardingRow.addView(makeFieldLabel("变更后的住宿类型"));
        boardingSpinner = makeSpinner(new String[]{"请选择", "走读", "住宿"});
        boardingRow.addView(boardingSpinner, fieldMargin());
        formSection.addView(boardingRow);

        // 新班级
        classRow = new LinearLayout(this);
        classRow.setOrientation(LinearLayout.VERTICAL);
        classRow.setVisibility(View.GONE);
        classRow.addView(makeFieldLabel("新班级"));
        newClassInput = new AutoCompleteTextView(this);
        styleInput(newClassInput);
        newClassInput.setHint("输入关键字或选择班级");
        newClassInput.setThreshold(1);
        newClassInput.setSingleLine(true);
        newClassInput.setFilters(new InputFilter[]{new InputFilter.LengthFilter(80)});
        newClassInput.setOnClickListener(v -> newClassInput.showDropDown());
        classRow.addView(newClassInput, fieldMargin());
        formSection.addView(classRow);

        // 证明拍照区
        proofRow = new LinearLayout(this);
        proofRow.setOrientation(LinearLayout.VERTICAL);
        proofRow.setVisibility(View.GONE);
        proofOpenButton = makeSecondaryButton("打开摄像头拍摄证明");
        proofOpenButton.setOnClickListener(v -> openProofCamera());
        proofRow.addView(proofOpenButton, fieldMargin());

        proofTextureView = new TextureView(this);
        proofTextureView.setVisibility(View.GONE);
        LinearLayout.LayoutParams ptvLp = new LinearLayout.LayoutParams(-1, dp(220));
        ptvLp.bottomMargin = dp(10);
        proofRow.addView(proofTextureView, ptvLp);

        proofCaptureButton = makePrimaryButton("拍摄证明");
        proofCaptureButton.setVisibility(View.GONE);
        proofCaptureButton.setOnClickListener(v -> captureProofPhoto());
        proofRow.addView(proofCaptureButton, fieldMargin());

        proofPreviewImage = new ImageView(this);
        proofPreviewImage.setScaleType(ImageView.ScaleType.FIT_CENTER);
        proofPreviewImage.setBackgroundColor(COLOR_LENS);
        proofPreviewImage.setVisibility(View.GONE);
        LinearLayout.LayoutParams ppiLp = new LinearLayout.LayoutParams(-1, dp(200));
        ppiLp.bottomMargin = dp(12);
        proofRow.addView(proofPreviewImage, ppiLp);
        formSection.addView(proofRow);

        // 配件
        formSection.addView(makeFieldLabel("配件"));
        LinearLayout accBox = new LinearLayout(this);
        accBox.setOrientation(LinearLayout.VERTICAL);
        cardCheck = makeOptionCheck("卡片", true, false);
        shellCheck = makeOptionCheck("卡壳", false, true);
        ropeCheck = makeOptionCheck("挂绳", false, true);
        photoCheck = makeOptionCheck("打印照片", false, true);
        accBox.addView(cardCheck, smallGap());
        accBox.addView(shellCheck, smallGap());
        accBox.addView(ropeCheck, smallGap());
        accBox.addView(photoCheck, fieldMargin());
        formSection.addView(accBox);

        // 备注
        formSection.addView(makeFieldLabel("备注（选填）"));
        noteInput = new EditText(this);
        styleInput(noteInput);
        noteInput.setMinLines(2);
        noteInput.setGravity(Gravity.TOP | Gravity.START);
        noteInput.setFilters(new InputFilter[]{new InputFilter.LengthFilter(200)});
        formSection.addView(noteInput, fieldMargin());

        // 合计
        LinearLayout totalRow = new LinearLayout(this);
        totalRow.setOrientation(LinearLayout.HORIZONTAL);
        totalRow.setGravity(Gravity.CENTER_VERTICAL);
        TextView totalLabel = new TextView(this);
        totalLabel.setText("应付合计");
        totalLabel.setTextColor(COLOR_INK);
        totalLabel.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        totalLabel.getPaint().setFakeBoldText(true);
        totalRow.addView(totalLabel, new LinearLayout.LayoutParams(0, -2, 1f));

        totalText = new TextView(this);
        totalText.setText("¥0.00");
        totalText.setTextColor(COLOR_ACCENT);
        totalText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 24);
        totalText.getPaint().setFakeBoldText(true);
        totalRow.addView(totalText);
        formSection.addView(totalRow, fieldMargin());

        submitButton = makePrimaryButton("提交登记");
        submitButton.setOnClickListener(v -> submitRegistration());
        formSection.addView(submitButton, smallGap());

        Button backButton = makeSecondaryButton("重新识别人脸");
        backButton.setOnClickListener(v -> resetToScan());
        formSection.addView(backButton, smallGap());

        resultText = new TextView(this);
        resultText.setTextColor(COLOR_MUTED);
        resultText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
        resultText.setPadding(0, dp(6), 0, 0);
        formSection.addView(resultText);

        root.addView(formSection, new LinearLayout.LayoutParams(-1, -2));
    }

    private void buildDoneSection(LinearLayout root) {
        doneSection = makeCard();
        doneSection.setOrientation(LinearLayout.VERTICAL);
        doneSection.setVisibility(View.GONE);

        TextView title = new TextView(this);
        title.setText("登记已提交");
        title.setTextColor(COLOR_INK);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 26);
        title.getPaint().setFakeBoldText(true);
        doneSection.addView(title, smallGap());

        doneMessageText = new TextView(this);
        doneMessageText.setText("请到管理端确认付款。");
        doneMessageText.setTextColor(COLOR_MUTED);
        doneMessageText.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        doneSection.addView(doneMessageText, fieldMargin());

        Button againButton = makePrimaryButton("登记下一位");
        againButton.setOnClickListener(v -> resetToScan());
        doneSection.addView(againButton);

        root.addView(doneSection, new LinearLayout.LayoutParams(-1, -2));
    }

    private void discoverServers() {
        serverConnected = false;
        updateIdentifyButtonState();
        discoverButton.setEnabled(false);
        connStatusText.setText("正在查找局域网管理端…");
        worker.execute(() -> {
            try {
                List<LanClient.ServerEndpoint> found = LanClient.discover();
                runOnUiThread(() -> onServersDiscovered(found));
            } catch (Exception e) {
                runOnUiThread(() -> {
                    discoverButton.setEnabled(true);
                    connStatusText.setText("查找失败：" + msgOf(e));
                });
            }
        });
    }

    private void onServersDiscovered(List<LanClient.ServerEndpoint> found) {
        discoverButton.setEnabled(true);
        if (found.isEmpty()) {
            connStatusText.setText("未找到管理端，请确认电脑端已开启监听并在同一 Wi-Fi");
            return;
        }
        if (found.size() == 1) {
            connectToEndpoint(found.get(0));
            return;
        }
        String[] items = new String[found.size()];
        for (int i = 0; i < found.size(); i++) {
            LanClient.ServerEndpoint ep = found.get(i);
            items[i] = ep.name + "  ·  " + ep.host + ":" + ep.port;
        }
        new AlertDialog.Builder(this)
            .setTitle("选择电脑管理端")
            .setItems(items, (d, which) -> connectToEndpoint(found.get(which)))
            .setNegativeButton("取消", null)
            .show();
    }

    private void connectToEndpoint(LanClient.ServerEndpoint endpoint) {
        connStatusText.setText("正在连接 " + endpoint.name + "…");
        discoverButton.setEnabled(false);
        worker.execute(() -> {
            try {
                lanClient.connect(endpoint);
                JSONObject pong = lanClient.ping();
                if (!pong.optBoolean("ok", false)) {
                    throw new Exception(pong.optString("message", "握手失败"));
                }
                String serverName = pong.optString("name", endpoint.name);
                runOnUiThread(() -> {
                    discoverButton.setEnabled(true);
                    serverConnected = true;
                    connStatusText.setText("已连接：" + serverName + " (" + endpoint.host + ":" + endpoint.port + ")");
                    updateIdentifyButtonState();
                });
            } catch (Exception e) {
                lanClient.close();
                runOnUiThread(() -> {
                    discoverButton.setEnabled(true);
                    serverConnected = false;
                    connStatusText.setText("连接失败：" + msgOf(e));
                    updateIdentifyButtonState();
                });
            }
        });
    }

    private void openFaceCamera() {
        faceCameraReady = false;
        updateIdentifyButtonState();
        retryCameraButton.setVisibility(View.GONE);
        faceTipsText.setVisibility(View.GONE);

        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            faceStatusText.setText("请允许使用摄像头以识别人脸");
            retryCameraButton.setVisibility(View.VISIBLE);
            requestPermissions(new String[]{Manifest.permission.CAMERA}, REQ_CAMERA_FACE);
            return;
        }

        cameraController.setListener(new CameraPreviewController.Listener() {
            @Override
            public void onCameraReady() {
                runOnUiThread(() -> {
                    faceCameraReady = true;
                    faceStatusText.setText("请将人脸放入圆框");
                    retryCameraButton.setVisibility(View.GONE);
                    updateIdentifyButtonState();
                });
            }

            @Override
            public void onCameraError(String message) {
                runOnUiThread(() -> {
                    faceCameraReady = false;
                    faceStatusText.setText(message);
                    retryCameraButton.setVisibility(View.VISIBLE);
                    updateIdentifyButtonState();
                });
            }
        });
        cameraController.start(faceTextureView, faceUseFrontCamera);
    }

    private void openProofCamera() {
        if (checkSelfPermission(Manifest.permission.CAMERA) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[]{Manifest.permission.CAMERA}, REQ_CAMERA_PROOF);
            return;
        }
        resetProof();
        proofOpenButton.setEnabled(false);
        // TextureView 必须先设为 VISIBLE 才会创建 SurfaceTexture 并触发 onSurfaceTextureAvailable
        proofTextureView.setVisibility(View.VISIBLE);
        proofCaptureButton.setVisibility(View.VISIBLE);
        proofCaptureButton.setEnabled(false);
        resultText.setText("正在打开证明摄像头…");
        cameraController.setListener(new CameraPreviewController.Listener() {
            @Override
            public void onCameraReady() {
                runOnUiThread(() -> {
                    proofOpenButton.setEnabled(true);
                    proofCaptureButton.setEnabled(true);
                    resultText.setText("");
                });
            }

            @Override
            public void onCameraError(String message) {
                runOnUiThread(() -> {
                    proofOpenButton.setEnabled(true);
                    proofTextureView.setVisibility(View.GONE);
                    proofCaptureButton.setVisibility(View.GONE);
                    resultText.setText(message);
                });
            }
        });
        cameraController.start(proofTextureView, false);
    }

    private void captureProofPhoto() {
        proofCaptureButton.setEnabled(false);
        worker.execute(() -> {
            byte[] jpeg = cameraController.captureJpeg(false, 1600, 512 * 1024);
            runOnUiThread(() -> {
                proofCaptureButton.setEnabled(true);
                if (jpeg == null || jpeg.length == 0) {
                    resultText.setText("拍摄失败，请重拍证明。");
                    return;
                }
                proofBytes = jpeg;
                Bitmap bmp = BitmapFactory.decodeByteArray(jpeg, 0, jpeg.length);
                proofPreviewImage.setImageBitmap(bmp);
                proofPreviewImage.setVisibility(View.VISIBLE);
                proofTextureView.setVisibility(View.GONE);
                proofCaptureButton.setVisibility(View.GONE);
                resultText.setText("");
                cameraController.stop();
            });
        });
    }

    private void startFaceIdentification() {
        if (identifying || !serverConnected || !faceCameraReady) return;
        liveLoopActive = false;
        if (faceBoxOverlay != null) faceBoxOverlay.clear();
        identifying = true;
        updateIdentifyButtonState();
        faceStatusText.setText("正在识别…");
        faceTipsText.setVisibility(View.GONE);

        worker.execute(() -> {
            try {
                JSONObject res = matchBurst(false);
                if (!res.optBoolean("ok", false) && res.optBoolean("retry", false)) {
                    runOnUiThread(() -> {
                        faceTipsText.setVisibility(View.VISIBLE);
                        faceStatusText.setText("请先让双眼清晰可见，准备重新识别");
                    });
                    Thread.sleep(2500);
                    res = matchBurst(true);
                }
                if (!res.optBoolean("ok", false)) {
                    throw new Exception(res.optString("message", "未能识别人脸"));
                }

                JSONObject cfg = lanClient.getConfig();
                if (!cfg.optBoolean("ok", false)) {
                    throw new Exception(cfg.optString("message", "无法读取收费标准和班级列表"));
                }

                JSONObject finalRes = res;
                runOnUiThread(() -> enterRegistrationForm(finalRes, cfg));
            } catch (Exception e) {
                runOnUiThread(() -> faceStatusText.setText(msgOf(e)));
            } finally {
                runOnUiThread(() -> {
                    identifying = false;
                    updateIdentifyButtonState();
                });
            }
        });
    }

    private JSONObject matchBurst(boolean guided) throws Exception {
        int count = guided ? 5 : 3;
        int maxBytes = (guided ? 100 : 170) * 1024;
        List<String> frames = new ArrayList<>(count);
        for (int i = 0; i < count; i++) {
            if (guided) {
                if (i == 0) runOnUiThread(() -> faceStatusText.setText("请离镜头近一点，保持正脸在圆框内"));
                if (i == 2) runOnUiThread(() -> faceStatusText.setText("请离镜头远一点，保持正脸在圆框内"));
                Thread.sleep(i == 0 || i == 2 ? 1100 : 240);
            } else if (i > 0) {
                Thread.sleep(160);
            }
            byte[] jpg = cameraController.captureJpeg(true, 960, maxBytes);
            if (jpg == null) {
                throw new Exception("画面无法读取，请重试。");
            }
            frames.add(Base64.encodeToString(jpg, Base64.NO_WRAP));
        }
        runOnUiThread(() -> faceStatusText.setText("正在比对…"));
        return lanClient.faceMatch(frames);
    }

    private void enterRegistrationForm(JSONObject faceRes, JSONObject cfg) {
        liveLoopActive = false;
        if (faceBoxOverlay != null) faceBoxOverlay.clear();
        cameraController.stop();
        faceCameraReady = false;

        authToken = faceRes.optString("token");
        personNameText.setText(faceRes.optString("name"));
        String dept = faceRes.optString("department");
        String cls = faceRes.optString("className");
        if (!TextUtils.isEmpty(dept) && !TextUtils.isEmpty(cls)) {
            personClassText.setText(dept + " · " + cls);
        } else {
            personClassText.setText(TextUtils.isEmpty(dept) ? cls : dept);
        }

        JSONObject prices = cfg.optJSONObject("prices");
        if (prices != null) {
            cardPriceCents = prices.optInt("card");
            shellPriceCents = prices.optInt("shell");
            ropePriceCents = prices.optInt("rope");
            photoPriceCents = prices.optInt("photo");
        }
        cardCheck.setText("卡片 " + money(cardPriceCents));
        shellCheck.setText("卡壳 " + money(shellPriceCents));
        ropeCheck.setText("挂绳 " + money(ropePriceCents));
        photoCheck.setText("打印照片 " + money(photoPriceCents));

        classOptions.clear();
        JSONArray classesArr = cfg.optJSONArray("classes");
        if (classesArr != null) {
            for (int i = 0; i < classesArr.length(); i++) {
                classOptions.add(classesArr.optString(i));
            }
        }
        ArrayAdapter<String> adapter = new ArrayAdapter<>(this,
            android.R.layout.simple_dropdown_item_1line, classOptions);
        newClassInput.setAdapter(adapter);

        resetFormInputs();
        updateTotal();

        scanSection.setVisibility(View.GONE);
        doneSection.setVisibility(View.GONE);
        formSection.setVisibility(View.VISIBLE);
    }

    private void onReasonChanged() {
        cameraController.stop();
        resetProof();
        String reason = selectedReason();
        boolean boarding = "更改住宿/走读".equals(reason);
        boolean changeClass = "更换班级".equals(reason);
        boardingRow.setVisibility(boarding ? View.VISIBLE : View.GONE);
        classRow.setVisibility(changeClass ? View.VISIBLE : View.GONE);
        proofRow.setVisibility((boarding || changeClass) ? View.VISIBLE : View.GONE);
    }

    private void submitRegistration() {
        String reason = selectedReason();
        if (TextUtils.isEmpty(reason)) {
            resultText.setText("请选择登记原因");
            return;
        }
        boolean boardingChange = "更改住宿/走读".equals(reason);
        boolean classChange = "更换班级".equals(reason);
        String boarding = boardingSpinner.getSelectedItemPosition() > 0
            ? String.valueOf(boardingSpinner.getSelectedItem()) : "";
        String newClass = newClassInput.getText().toString().trim();
        if (boardingChange && TextUtils.isEmpty(boarding)) {
            resultText.setText("请选择变更后的住宿类型");
            return;
        }
        if (classChange && TextUtils.isEmpty(newClass)) {
            resultText.setText("请输入或选择新班级");
            return;
        }
        if ((boardingChange || classChange) && proofBytes == null) {
            resultText.setText("请先拍摄证明。");
            return;
        }

        submitButton.setEnabled(false);
        resultText.setText("正在提交…");

        JSONObject payload = new JSONObject();
        try {
            payload.put("token", authToken);
            payload.put("reason", reason);
            if (boardingChange) payload.put("boarding", boarding);
            if (classChange) payload.put("newClass", newClass);
            JSONArray acc = new JSONArray();
            if (shellCheck.isChecked()) acc.put("卡壳");
            if (ropeCheck.isChecked()) acc.put("挂绳");
            if (photoCheck.isChecked()) acc.put("打印照片");
            payload.put("accessories", acc);
            payload.put("note", noteInput.getText().toString().trim());
            if (proofBytes != null) {
                payload.put("proof", Base64.encodeToString(proofBytes, Base64.NO_WRAP));
            }
        } catch (Exception e) {
            submitButton.setEnabled(true);
            resultText.setText("构建请求失败");
            return;
        }

        worker.execute(() -> {
            try {
                JSONObject res = lanClient.submitRegistration(payload);
                if (!res.optBoolean("ok", false)) {
                    throw new Exception(res.optString("message", "提交失败"));
                }
                String msg = res.optString("message", "登记已提交，请到管理端确认付款。");
                runOnUiThread(() -> {
                    submitButton.setEnabled(true);
                    cameraController.stop();
                    formSection.setVisibility(View.GONE);
                    doneMessageText.setText(msg);
                    doneSection.setVisibility(View.VISIBLE);
                });
            } catch (Exception e) {
                runOnUiThread(() -> {
                    submitButton.setEnabled(true);
                    resultText.setText(msgOf(e));
                });
            }
        });
    }

    private void resetToScan() {
        cameraController.stop();
        authToken = null;
        resetFormInputs();
        formSection.setVisibility(View.GONE);
        doneSection.setVisibility(View.GONE);
        scanSection.setVisibility(View.VISIBLE);
        faceTipsText.setVisibility(View.GONE);
        faceStatusText.setText("请将人脸放入圆框");
        openFaceCamera();
    }

    private void resetFormInputs() {
        reasonSpinner.setSelection(0);
        boardingSpinner.setSelection(0);
        newClassInput.setText("");
        shellCheck.setChecked(false);
        ropeCheck.setChecked(false);
        photoCheck.setChecked(false);
        noteInput.setText("");
        resultText.setText("");
        resetProof();
        boardingRow.setVisibility(View.GONE);
        classRow.setVisibility(View.GONE);
        proofRow.setVisibility(View.GONE);
    }

    private void resetProof() {
        proofBytes = null;
        proofPreviewImage.setImageDrawable(null);
        proofPreviewImage.setVisibility(View.GONE);
        proofTextureView.setVisibility(View.GONE);
        proofCaptureButton.setVisibility(View.GONE);
    }

    private String selectedReason() {
        return reasonSpinner.getSelectedItemPosition() > 0
            ? String.valueOf(reasonSpinner.getSelectedItem()) : "";
    }

    private void updateTotal() {
        int total = cardPriceCents;
        if (shellCheck.isChecked()) total += shellPriceCents;
        if (ropeCheck.isChecked()) total += ropePriceCents;
        if (photoCheck.isChecked()) total += photoPriceCents;
        totalText.setText(money(total));
    }

    private void updateIdentifyButtonState() {
        identifyButton.setEnabled(serverConnected && faceCameraReady && !identifying);
        maybeStartLiveLoop();
    }

    private void maybeStartLiveLoop() {
        if (!liveEnabled || liveLoopActive || identifying || !serverConnected || !faceCameraReady) return;
        if (scanSection == null || scanSection.getVisibility() != View.VISIBLE) return;
        liveLoopActive = true;
        liveWorker.execute(() -> {
            String lastMatchedName = null;
            int streak = 0;
            while (liveLoopActive && liveEnabled && serverConnected && faceCameraReady && !identifying) {
                try {
                    byte[] jpg = cameraController.captureJpeg(true, 640, 140 * 1024);
                    if (jpg == null || !liveLoopActive) {
                        Thread.sleep(250);
                        continue;
                    }
                    JSONObject res = lanClient.faceLive(Base64.encodeToString(jpg, Base64.NO_WRAP));
                    if (!liveLoopActive) break;
                    if (!res.optBoolean("ok", false)) {
                        String msg = res.optString("message");
                        if (!TextUtils.isEmpty(msg)) {
                            runOnUiThread(() -> faceStatusText.setText(msg));
                        }
                        Thread.sleep(900);
                        continue;
                    }
                    if (res.optBoolean("busy", false)) {
                        Thread.sleep(180);
                        continue;
                    }

                    JSONArray boxes = res.optJSONArray("boxes");
                    float[] firstBox = null;
                    if (boxes != null && boxes.length() == 1) {
                        JSONArray b = boxes.optJSONArray(0);
                        if (b != null && b.length() == 4) {
                            firstBox = new float[]{
                                (float) b.optDouble(0), (float) b.optDouble(1),
                                (float) b.optDouble(2), (float) b.optDouble(3)
                            };
                        }
                    }

                    boolean matched = res.optBoolean("matched", false) && !TextUtils.isEmpty(res.optString("token"));
                    float[] boxToDraw = firstBox;
                    if (matched) {
                        String name = res.optString("name");
                        if (name.equals(lastMatchedName)) streak++;
                        else {
                            lastMatchedName = name;
                            streak = 1;
                        }
                        int curStreak = streak;
                        runOnUiThread(() -> {
                            faceBoxOverlay.updateBox(boxToDraw, true);
                            faceStatusText.setText(curStreak >= 2 ? "已识别：" + name : "正在确认：" + name + "…");
                        });
                        if (streak >= 2) {
                            liveLoopActive = false;
                            JSONObject cfg = lanClient.getConfig();
                            if (cfg.optBoolean("ok", false)) {
                                JSONObject finalFace = res;
                                runOnUiThread(() -> enterRegistrationForm(finalFace, cfg));
                                return;
                            }
                        }
                    } else {
                        lastMatchedName = null;
                        streak = 0;
                        String hint = res.optString("message");
                        runOnUiThread(() -> {
                            if (boxToDraw != null) faceBoxOverlay.updateBox(boxToDraw, false);
                            else faceBoxOverlay.clear();
                            if (!TextUtils.isEmpty(hint)) faceStatusText.setText(hint);
                            else faceStatusText.setText(boxToDraw != null ? "正在实时识别…" : "请将人脸放入圆框");
                        });
                    }
                    Thread.sleep(280);
                } catch (InterruptedException e) {
                    break;
                } catch (Exception ignored) {
                    try { Thread.sleep(600); } catch (InterruptedException ie) { break; }
                }
            }
            liveLoopActive = false;
        });
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        boolean granted = grantResults.length > 0 && grantResults[0] == PackageManager.PERMISSION_GRANTED;
        if (requestCode == REQ_CAMERA_FACE) {
            if (granted) openFaceCamera();
            else {
                faceStatusText.setText("未授予摄像头权限，无法识别人脸");
                retryCameraButton.setVisibility(View.VISIBLE);
            }
        } else if (requestCode == REQ_CAMERA_PROOF) {
            if (granted) openProofCamera();
            else resultText.setText("未授予摄像头权限，无法拍摄证明");
        }
    }

    @Override
    protected void onPause() {
        super.onPause();
        liveLoopActive = false;
        if (faceBoxOverlay != null) faceBoxOverlay.clear();
        if (cameraController != null) cameraController.stop();
        faceCameraReady = false;
        updateIdentifyButtonState();
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (scanSection != null && scanSection.getVisibility() == View.VISIBLE
            && checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
            openFaceCamera();
        }
    }

    @Override
    protected void onDestroy() {
        liveLoopActive = false;
        if (cameraController != null) cameraController.stop();
        lanClient.close();
        liveWorker.shutdownNow();
        worker.shutdownNow();
        super.onDestroy();
    }

    // --- UI 辅助构造函数 ---

    private LinearLayout makeCard() {
        LinearLayout card = new LinearLayout(this);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(COLOR_PANEL);
        bg.setCornerRadius(dp(14));
        bg.setStroke(dp(1), COLOR_LINE);
        card.setBackground(bg);
        int p = dp(18);
        card.setPadding(p, p, p, p);
        return card;
    }

    private Button makePrimaryButton(String text) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextColor(0xFFFFFFFF);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 16);
        b.getPaint().setFakeBoldText(true);
        b.setMinimumHeight(dp(48));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(COLOR_ACCENT);
        bg.setCornerRadius(dp(9));
        b.setBackground(bg);
        return b;
    }

    private Button makeSecondaryButton(String text) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextColor(COLOR_INK);
        b.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        b.getPaint().setFakeBoldText(true);
        b.setMinimumHeight(dp(46));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(COLOR_PANEL);
        bg.setCornerRadius(dp(9));
        bg.setStroke(dp(1), COLOR_LINE);
        b.setBackground(bg);
        return b;
    }

    private TextView makeFieldLabel(String text) {
        TextView tv = new TextView(this);
        tv.setText(text);
        tv.setTextColor(COLOR_INK);
        tv.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        tv.getPaint().setFakeBoldText(true);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.bottomMargin = dp(6);
        tv.setLayoutParams(lp);
        return tv;
    }

    private Spinner makeSpinner(String[] options) {
        Spinner s = new Spinner(this);
        ArrayAdapter<String> adapter = new ArrayAdapter<>(this,
            android.R.layout.simple_spinner_item, options);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        s.setAdapter(adapter);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(COLOR_BG);
        bg.setCornerRadius(dp(8));
        bg.setStroke(dp(1), COLOR_LINE);
        s.setBackground(bg);
        s.setMinimumHeight(dp(46));
        s.setPadding(dp(8), dp(4), dp(8), dp(4));
        return s;
    }

    private void styleInput(EditText et) {
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(COLOR_BG);
        bg.setCornerRadius(dp(8));
        bg.setStroke(dp(1), COLOR_LINE);
        et.setBackground(bg);
        et.setTextColor(COLOR_INK);
        et.setHintTextColor(COLOR_MUTED);
        et.setMinimumHeight(dp(46));
        et.setPadding(dp(12), dp(10), dp(12), dp(10));
    }

    private CheckBox makeOptionCheck(String label, boolean checked, boolean enabled) {
        CheckBox cb = new CheckBox(this);
        cb.setText(label);
        cb.setChecked(checked);
        cb.setEnabled(enabled);
        cb.setTextColor(COLOR_INK);
        cb.setTextSize(TypedValue.COMPLEX_UNIT_SP, 15);
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(COLOR_PANEL);
        bg.setCornerRadius(dp(8));
        bg.setStroke(dp(1), COLOR_LINE);
        cb.setBackground(bg);
        cb.setMinimumHeight(dp(44));
        cb.setPadding(dp(10), dp(6), dp(10), dp(6));
        if (enabled) {
            cb.setOnCheckedChangeListener((buttonView, isChecked) -> updateTotal());
        }
        return cb;
    }

    private LinearLayout.LayoutParams fieldMargin() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.bottomMargin = dp(14);
        return lp;
    }

    private LinearLayout.LayoutParams smallGap() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.bottomMargin = dp(8);
        return lp;
    }

    private int dp(int value) {
        return Math.round(TypedValue.applyDimension(
            TypedValue.COMPLEX_UNIT_DIP, value, getResources().getDisplayMetrics()));
    }

    private static String money(int cents) {
        return String.format(Locale.US, "¥%.2f", cents / 100.0);
    }

    private static String msgOf(Exception e) {
        String msg = e.getLocalizedMessage();
        return TextUtils.isEmpty(msg) ? "请检查 Wi-Fi 网络连接" : msg;
    }
}
