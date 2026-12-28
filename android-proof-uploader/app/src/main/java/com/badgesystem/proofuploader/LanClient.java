package com.badgesystem.proofuploader;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.EOFException;
import java.io.IOException;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.Socket;
import java.net.SocketTimeoutException;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * 非 HTTP 局域网通信客户端：
 * 1) UDP 17893 发现电脑管理端；
 * 2) TCP 17896 使用 BMG2 魔数 + 4 字节大端长度 + UTF-8 JSON 帧通信。
 */
public final class LanClient {
    public static final int DISCOVERY_PORT = 17893;
    public static final int DEFAULT_TCP_PORT = 17896;
    private static final byte[] MAGIC = {'B', 'M', 'G', '2'};
    private static final int MAX_FRAME_BYTES = 2 * 1024 * 1024;
    private static final int CONNECT_TIMEOUT_MS = 3500;
    private static final int READ_TIMEOUT_MS = 15000;

    public static final class ServerEndpoint {
        public final String id;
        public final String name;
        public final String host;
        public final int port;
        public final boolean directMaster;

        public ServerEndpoint(String id, String name, String host, int port, boolean directMaster) {
            this.id = id;
            this.name = name;
            this.host = host;
            this.port = port;
            this.directMaster = directMaster;
        }
    }

    private final AtomicInteger seq = new AtomicInteger(1);
    private final Object lock = new Object();
    private ServerEndpoint currentEndpoint;
    private Socket socket;
    private DataInputStream in;
    private BufferedOutputStream out;

    public static List<ServerEndpoint> discover() throws IOException {
        LinkedHashMap<String, ServerEndpoint> found = new LinkedHashMap<>();
        try (DatagramSocket udp = new DatagramSocket()) {
            udp.setBroadcast(true);
            udp.setSoTimeout(350);
            byte[] probe = "BADGE_MOBILE_DISCOVER_V1".getBytes(StandardCharsets.UTF_8);
            for (InetAddress address : broadcastAddresses()) {
                try {
                    udp.send(new DatagramPacket(probe, probe.length, address, DISCOVERY_PORT));
                } catch (IOException ignored) {
                }
            }
            long deadline = System.currentTimeMillis() + 1800;
            while (System.currentTimeMillis() < deadline) {
                try {
                    byte[] buf = new byte[4096];
                    DatagramPacket packet = new DatagramPacket(buf, buf.length);
                    udp.receive(packet);
                    String raw = new String(packet.getData(), 0, packet.getLength(), StandardCharsets.UTF_8);
                    JSONObject json = new JSONObject(raw);
                    String type = json.optString("type");
                    if ("badge-mobile-server".equals(type)) {
                        String host = packet.getAddress().getHostAddress();
                        int port = json.optInt("tcp_port", DEFAULT_TCP_PORT);
                        if (port <= 0 || port > 65535 || !isPrivateLanHost(host)) continue;
                        String key = host + ":" + port;
                        String name = json.optString("name", "胸卡管理端");
                        found.put(key, new ServerEndpoint(json.optString("id"), name, host, port, true));
                    } else if ("badge-proof-listener".equals(type)) {
                        String host = json.optString("master_host").trim();
                        int port = json.optInt("mobile_port", DEFAULT_TCP_PORT);
                        if (host.isEmpty() || port <= 0 || port > 65535 || !isPrivateLanHost(host)) continue;
                        String key = host + ":" + port;
                        if (!found.containsKey(key)) {
                            String name = json.optString("name", "登记端关联管理端");
                            found.put(key, new ServerEndpoint(json.optString("id"), name, host, port, false));
                        }
                    }
                } catch (SocketTimeoutException ignored) {
                } catch (Exception ignored) {
                }
            }
        }
        return new ArrayList<>(found.values());
    }

    private static Set<InetAddress> broadcastAddresses() throws IOException {
        Set<InetAddress> addresses = new LinkedHashSet<>();
        addresses.add(InetAddress.getByName("255.255.255.255"));
        for (NetworkInterface network : Collections.list(NetworkInterface.getNetworkInterfaces())) {
            if (!network.isUp() || network.isLoopback()) continue;
            for (InterfaceAddress entry : network.getInterfaceAddresses()) {
                if (entry.getAddress() instanceof Inet4Address && entry.getBroadcast() != null) {
                    addresses.add(entry.getBroadcast());
                }
            }
        }
        return addresses;
    }

    private static boolean isPrivateLanHost(String host) {
        try {
            for (InetAddress address : InetAddress.getAllByName(host)) {
                if (address instanceof Inet4Address && address.isSiteLocalAddress()
                    && !address.isLoopbackAddress()) {
                    return true;
                }
            }
        } catch (Exception ignored) {
        }
        return false;
    }

    public void connect(ServerEndpoint endpoint) throws IOException {
        synchronized (lock) {
            closeLocked();
            currentEndpoint = endpoint;
            ensureConnectedLocked();
        }
    }

    public void close() {
        synchronized (lock) {
            closeLocked();
            currentEndpoint = null;
        }
    }

    public ServerEndpoint getCurrentEndpoint() {
        synchronized (lock) {
            return currentEndpoint;
        }
    }

    public JSONObject ping() throws Exception {
        JSONObject req = new JSONObject();
        req.put("op", "ping");
        return request(req);
    }

    public JSONObject getConfig() throws Exception {
        JSONObject req = new JSONObject();
        req.put("op", "get_config");
        return request(req);
    }

    public JSONObject faceLive(String base64Jpeg) throws Exception {
        JSONObject req = new JSONObject();
        req.put("op", "face_live");
        req.put("image", base64Jpeg);
        return request(req);
    }

    public JSONObject faceMatch(List<String> base64Frames) throws Exception {
        JSONObject req = new JSONObject();
        req.put("op", "face_match");
        JSONArray arr = new JSONArray();
        for (String f : base64Frames) arr.put(f);
        req.put("frames", arr);
        return request(req);
    }

    public JSONObject submitRegistration(JSONObject payload) throws Exception {
        JSONObject req = new JSONObject(payload.toString());
        req.put("op", "submit_registration");
        return request(req);
    }

    public JSONObject request(JSONObject req) throws Exception {
        synchronized (lock) {
            if (currentEndpoint == null) {
                throw new IOException("尚未连接管理端");
            }
            String id = String.valueOf(seq.getAndIncrement());
            req.put("id", id);
            byte[] jsonBytes = req.toString().getBytes(StandardCharsets.UTF_8);
            if (jsonBytes.length > MAX_FRAME_BYTES) {
                throw new IOException("请求数据过大");
            }

            IOException lastIo = null;
            for (int attempt = 0; attempt < 2; attempt++) {
                try {
                    ensureConnectedLocked();
                    writeFrameLocked(jsonBytes);
                    return readFrameLocked();
                } catch (IOException e) {
                    lastIo = e;
                    closeLocked();
                }
            }
            throw lastIo != null ? lastIo : new IOException("网络通信失败");
        }
    }

    private void ensureConnectedLocked() throws IOException {
        if (socket != null && socket.isConnected() && !socket.isClosed()) return;
        Socket s = new Socket();
        s.setTcpNoDelay(true);
        s.setSoTimeout(READ_TIMEOUT_MS);
        s.connect(new InetSocketAddress(currentEndpoint.host, currentEndpoint.port), CONNECT_TIMEOUT_MS);
        socket = s;
        in = new DataInputStream(new BufferedInputStream(s.getInputStream()));
        out = new BufferedOutputStream(s.getOutputStream());
    }

    private void writeFrameLocked(byte[] jsonBytes) throws IOException {
        ByteBuffer header = ByteBuffer.allocate(8);
        header.put(MAGIC);
        header.putInt(jsonBytes.length);
        out.write(header.array());
        out.write(jsonBytes);
        out.flush();
    }

    private JSONObject readFrameLocked() throws Exception {
        byte[] header = new byte[8];
        try {
            in.readFully(header);
        } catch (EOFException e) {
            throw new IOException("管理端已断开连接", e);
        }
        for (int i = 0; i < 4; i++) {
            if (header[i] != MAGIC[i]) {
                throw new IOException("协议响应帧头无效");
            }
        }
        int len = ByteBuffer.wrap(header, 4, 4).getInt();
        if (len <= 0 || len > MAX_FRAME_BYTES) {
            throw new IOException("协议响应长度无效");
        }
        byte[] body = new byte[len];
        in.readFully(body);
        return new JSONObject(new String(body, StandardCharsets.UTF_8));
    }

    private void closeLocked() {
        if (socket != null) {
            try {
                socket.close();
            } catch (IOException ignored) {
            }
        }
        socket = null;
        in = null;
        out = null;
    }
}
