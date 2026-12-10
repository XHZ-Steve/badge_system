package com.badgesystem.proofuploader;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.webkit.PermissionRequest;
import android.webkit.SslErrorHandler;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.TextView;

import org.json.JSONObject;

import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.SocketTimeoutException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Android shell for the same camera recognition and registration page used by web clients. */
public final class MainActivity extends Activity {
    private static final int REQUEST_CAMERA_PERMISSION = 2001;

    private static final class Listener {
        final String id, name, url;
        Listener(String id, String name, String url) {
            this.id = id; this.name = name; this.url = url;
        }
    }

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private TextView statusText;
    private Button discoverButton;
    private WebView webView;
    private PermissionRequest pendingCameraRequest;
    private String registrationUrl;
    private boolean pageLoadFailed;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        buildUi();
        discover();
    }

    private void buildUi() {
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setBackgroundColor(0xfff5f7fb);
        statusText = new TextView(this);
        statusText.setText("正在查找登记端…");
        statusText.setTextSize(16);
        statusText.setPadding(20, 16, 12, 8);
        root.addView(statusText, new LinearLayout.LayoutParams(-1, -2));
        discoverButton = new Button(this);
        discoverButton.setText("重新查找登记端");
        discoverButton.setOnClickListener(v -> discover());
        root.addView(discoverButton, new LinearLayout.LayoutParams(-1, -2));
        webView = new WebView(this);
        webView.setVisibility(View.GONE);
        webView.getSettings().setJavaScriptEnabled(true);
        webView.getSettings().setDomStorageEnabled(true);
        webView.getSettings().setMediaPlaybackRequiresUserGesture(false);
        webView.getSettings().setAllowFileAccess(false);
        webView.getSettings().setAllowContentAccess(false);
        webView.getSettings().setMixedContentMode(android.webkit.WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        webView.setWebChromeClient(new WebChromeClient() {
            @Override public void onPermissionRequest(PermissionRequest request) {
                Uri origin = request.getOrigin();
                Uri expected = Uri.parse(registrationUrl == null ? "" : registrationUrl);
                if (!"https".equalsIgnoreCase(origin.getScheme())
                    || !origin.getHost().equalsIgnoreCase(expected.getHost())
                    || origin.getPort() != expected.getPort()) {
                    request.deny();
                    return;
                }
                runOnUiThread(() -> requestCamera(request));
            }
        });
        webView.setWebViewClient(new WebViewClient() {
            @Override public boolean shouldOverrideUrlLoading(WebView view, WebResourceRequest request) {
                Uri requested = request.getUrl();
                Uri base = Uri.parse(registrationUrl == null ? "" : registrationUrl);
                boolean sameOrigin = "https".equalsIgnoreCase(requested.getScheme())
                    && requested.getHost() != null && requested.getHost().equalsIgnoreCase(base.getHost())
                    && requested.getPort() == base.getPort();
                return !sameOrigin;
            }
            @Override public void onPageFinished(WebView view, String url) {
                if (pageLoadFailed) return;
                statusText.setText("胸卡登记");
                discoverButton.setVisibility(View.GONE);
                webView.setVisibility(View.VISIBLE);
            }
            @Override public void onReceivedSslError(WebView view, SslErrorHandler handler,
                                                     android.net.http.SslError error) {
                handler.cancel();
                pageLoadFailed = true;
                showConnectionError("HTTPS 证书未受信任，请先在手机上信任管理端证书。");
            }
            @Override public void onReceivedError(WebView view, WebResourceRequest request,
                                                  android.webkit.WebResourceError error) {
                if (request.isForMainFrame()) {
                    pageLoadFailed = true;
                    showConnectionError("无法打开登记页面，请检查手机与管理端网络。");
                }
            }
        });
        root.addView(webView, new LinearLayout.LayoutParams(-1, 0, 1));
        setContentView(root);
    }

    private void discover() {
        registrationUrl = null;
        pageLoadFailed = false;
        webView.setVisibility(View.GONE);
        discoverButton.setVisibility(View.VISIBLE);
        discoverButton.setEnabled(false);
        statusText.setText("正在查找登记端…");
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
                        String url = json.optString("registration_url").trim();
                        if (!url.startsWith("https://")) continue;
                        String id = json.optString("id");
                        String key = id.isEmpty() ? url : id;
                        found.put(key, new Listener(id, json.optString("name", "登记端"), url));
                    } catch (SocketTimeoutException ignored) { }
                }
            } catch (Exception error) {
                runOnUiThread(() -> showConnectionError("查找失败：" + messageOf(error)));
                return;
            }
            List<Listener> listeners = new ArrayList<>(found.values());
            runOnUiThread(() -> presentListeners(listeners));
        });
    }

    private Set<InetAddress> broadcastAddresses() throws Exception {
        Set<InetAddress> addresses = new LinkedHashSet<>();
        addresses.add(InetAddress.getByName("255.255.255.255"));
        for (NetworkInterface network : Collections.list(NetworkInterface.getNetworkInterfaces())) {
            if (!network.isUp() || network.isLoopback()) continue;
            for (InterfaceAddress entry : network.getInterfaceAddresses())
                if (entry.getAddress() instanceof Inet4Address && entry.getBroadcast() != null)
                    addresses.add(entry.getBroadcast());
        }
        return addresses;
    }

    private void presentListeners(List<Listener> listeners) {
        discoverButton.setEnabled(true);
        if (listeners.isEmpty()) {
            showConnectionError("未找到登记端，请确认管理端和登记端已启动并位于同一局域网。");
        } else if (listeners.size() == 1) {
            openRegistration(listeners.get(0));
        } else {
            String[] labels = new String[listeners.size()];
            for (int i = 0; i < listeners.size(); ++i)
                labels[i] = listeners.get(i).name + "  ·  " + Uri.parse(listeners.get(i).url).getHost();
            new AlertDialog.Builder(this).setTitle("选择登记端").setItems(labels,
                (dialog, which) -> openRegistration(listeners.get(which)))
                .setNegativeButton("取消", null).show();
        }
    }

    private void openRegistration(Listener listener) {
        Uri url = Uri.parse(listener.url);
        if (!"https".equalsIgnoreCase(url.getScheme()) || url.getPort() != 17894
            || url.getHost() == null || !isPrivateLanHost(url.getHost())) {
            showConnectionError("登记端提供的 HTTPS 地址无效，请检查管理端连接设置。");
            return;
        }
        registrationUrl = listener.url;
        pageLoadFailed = false;
        statusText.setText("正在打开管理端登记页面…");
        webView.loadUrl(registrationUrl);
    }

    private boolean isPrivateLanHost(String host) {
        try {
            for (InetAddress address : InetAddress.getAllByName(host))
                if (address instanceof Inet4Address && address.isSiteLocalAddress()
                    && !address.isLoopbackAddress()) return true;
        } catch (Exception ignored) { }
        return false;
    }

    private void requestCamera(PermissionRequest request) {
        boolean requestsVideo = false;
        for (String resource : request.getResources())
            if (PermissionRequest.RESOURCE_VIDEO_CAPTURE.equals(resource)) requestsVideo = true;
        if (!requestsVideo) { request.deny(); return; }
        if (checkSelfPermission(Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
            request.grant(new String[]{PermissionRequest.RESOURCE_VIDEO_CAPTURE});
        } else {
            if (pendingCameraRequest != null) pendingCameraRequest.deny();
            pendingCameraRequest = request;
            requestPermissions(new String[]{Manifest.permission.CAMERA}, REQUEST_CAMERA_PERMISSION);
        }
    }

    @Override public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(requestCode, permissions, results);
        if (requestCode != REQUEST_CAMERA_PERMISSION || pendingCameraRequest == null) return;
        if (results.length > 0 && results[0] == PackageManager.PERMISSION_GRANTED)
            pendingCameraRequest.grant(new String[]{PermissionRequest.RESOURCE_VIDEO_CAPTURE});
        else pendingCameraRequest.deny();
        pendingCameraRequest = null;
    }

    private void showConnectionError(String message) {
        statusText.setText(message);
        discoverButton.setVisibility(View.VISIBLE);
        discoverButton.setEnabled(true);
    }

    private static String messageOf(Exception error) {
        return error.getLocalizedMessage() == null ? "请检查 Wi-Fi 连接" : error.getLocalizedMessage();
    }

    @Override public void onBackPressed() {
        if (webView != null && webView.canGoBack()) webView.goBack();
        else super.onBackPressed();
    }

    @Override protected void onDestroy() {
        if (pendingCameraRequest != null) pendingCameraRequest.deny();
        worker.shutdownNow();
        if (webView != null) webView.destroy();
        super.onDestroy();
    }
}
