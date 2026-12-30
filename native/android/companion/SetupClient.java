package io.github.whlsxl.ptrrelay;

import android.app.Activity;
import android.app.AlertDialog;
import android.net.nsd.NsdManager;
import android.net.nsd.NsdServiceInfo;
import android.util.DisplayMetrics;
import android.widget.*;
import java.io.*;
import java.net.*;
import java.nio.ByteBuffer;
import java.security.*;
import java.security.spec.*;
import java.util.*;
import javax.crypto.*;
import javax.crypto.spec.*;

final class SetupClient {
    private final Activity owner;
    private final TextView info;
    private final NsdManager nsd;
    private NsdManager.DiscoveryListener scan;
    private AlertDialog dialog;
    private Socket socket;

    private static boolean local(InetAddress address) {
        return address != null && !address.isLoopbackAddress() &&
                (address.isSiteLocalAddress() || address.isLinkLocalAddress()
                || (address instanceof Inet6Address && (address.getAddress()[0] & 254) == 252));
    }
    private int generation;
    private final Runnable timeout = () -> finish("同步超时，请重新发现主机");

    SetupClient(Activity owner, TextView info) {
        this.owner = owner;
        this.info = info;
        nsd = owner.getSystemService(NsdManager.class);
    }

    synchronized void cancel() {
        generation++;
        info.removeCallbacks(timeout);
        stopScan();
        if (dialog != null) { dialog.dismiss(); dialog = null; }
        if (socket != null) {
            try { socket.close(); } catch (IOException ignored) {}
            socket = null;
        }
    }
    private void finish(String status) { cancel(); info.setText(status); }
    private void stopScan() {
        if (scan == null) return;
        try { nsd.stopServiceDiscovery(scan); } catch (RuntimeException ignored) {}
        scan = null;
    }
    private void post(int id, Runnable task) {
        info.post(() -> { if (id == generation) task.run(); });
    }

    void start() {
        cancel();
        int id = generation;
        info.setText("正在发现主机…");
        info.postDelayed(timeout, 60000);
        Map<String,NsdServiceInfo> hosts = new HashMap<>();
        ArrayAdapter<String> list = new ArrayAdapter<>(owner, android.R.layout.simple_list_item_1);
        dialog = new AlertDialog.Builder(owner).setTitle("选择主机 · 等待局域网广播")
                .setAdapter(list, (d, i) -> {
                    NsdServiceInfo service = hosts.get(list.getItem(i));
                    stopScan();
                    if (service == null) { finish("主机已离线"); return; }
                    info.setText("正在连接主机…");
                    resolve(id, service);
                }).setOnCancelListener(d -> finish("已取消同步")).show();
        scan = new NsdManager.DiscoveryListener() {
            public void onDiscoveryStarted(String type) {}
            public void onDiscoveryStopped(String type) {}
            public void onStopDiscoveryFailed(String type, int error) {}
            public void onStartDiscoveryFailed(String type, int error) {
                post(id, () -> finish("发现失败，请检查局域网权限"));
            }
            public void onServiceFound(NsdServiceInfo service) {
                String name = service.getServiceName();
                post(id, () -> {
                    if (scan != this || name.trim().isEmpty() || name.matches(".*[\\p{Cc}\\p{Cf}].*") || hosts.size() >= 32) return;
                    if (hosts.put(name, service) == null) list.add(name);
                });
            }
            public void onServiceLost(NsdServiceInfo service) {
                post(id, () -> {
                    if (scan == this && hosts.remove(service.getServiceName()) != null)
                        list.remove(service.getServiceName());
                });
            }
        };
        try { nsd.discoverServices("_ptrrelay._tcp", NsdManager.PROTOCOL_DNS_SD, scan); }
        catch (RuntimeException denied) { finish("请检查局域网权限"); }
    }

    private void resolve(int id, NsdServiceInfo service) {
        try {
            nsd.resolveService(service, new NsdManager.ResolveListener() {
                public void onResolveFailed(NsdServiceInfo s, int error) {
                    post(id, () -> finish("无法解析主机，请重新发现"));
                }
                public void onServiceResolved(NsdServiceInfo s) {
                    post(id, () -> {
                        new Thread(() -> connect(id, s), "PtrRelay-setup").start();
                    });
                }
            });
        } catch (RuntimeException denied) { finish("解析失败，请检查网络"); }
    }

    private static byte[] digest(String purpose, byte[] secret, byte[] host, byte[] pad) throws Exception {
        MessageDigest hash = MessageDigest.getInstance("SHA-256");
        hash.update(purpose.getBytes("US-ASCII"));
        hash.update(secret);
        hash.update(host);
        return hash.digest(pad);
    }

    private void connect(int id, NsdServiceInfo service) {
        List<InetAddress> addresses = android.os.Build.VERSION.SDK_INT >= 34
                ? new ArrayList<>(service.getHostAddresses())
                : new ArrayList<>(Collections.singletonList(service.getHost()));
        addresses.removeIf(a -> !local(a));
        addresses.sort(Comparator.comparingInt(a -> a instanceof Inet4Address ? 0 : 1));
        if (addresses.isEmpty()) {
            post(id, () -> finish("没有可用的局域网地址，请检查 Wi-Fi 和主机网络"));
            return;
        }
        for (InetAddress address : addresses) {
            Socket candidate = new Socket();
            synchronized (this) {
                if (generation != id) return;
                socket = candidate;
            }
            try {
                if (android.os.Build.VERSION.SDK_INT >= 33 && service.getNetwork() != null)
                    service.getNetwork().bindSocket(candidate);
                candidate.connect(new InetSocketAddress(address, service.getPort()), 2200);
                handshake(id, candidate);
                return;
            } catch (IOException | RuntimeException failure) {
                try { candidate.close(); } catch (IOException ignored) {}
            }
        }
        post(id, () -> {
            finish("连接超时，请检查 PtrRelay 的网络访问开关和主机发布状态");
            dialog = new AlertDialog.Builder(owner).setTitle("发现了主机，但无法连接")
                .setMessage("系统能发现主机时，仍可能限制应用联网。请在应用信息的网络或流量设置中允许 PtrRelay 访问网络，并确认主机仍在发布。")
                .setNegativeButton("取消", null)
                .setPositiveButton("查看应用信息", (d, n) -> {
                    try {
                        owner.startActivity(new android.content.Intent(
                            android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                            android.net.Uri.parse("package:" + owner.getPackageName())));
                    } catch (android.content.ActivityNotFoundException ignored) {
                        info.setText("请手动打开系统设置 → 应用 → PtrRelay");
                    }
                }).show();
        });
    }

    private void handshake(int id, Socket c) {
        try {
            c.setSoTimeout(6000);
            byte[] host = new byte[65];
            new DataInputStream(c.getInputStream()).readFully(host);
            if (host[0] != 4) throw new IOException();
            KeyPairGenerator generator = KeyPairGenerator.getInstance("EC");
            generator.initialize(new ECGenParameterSpec("secp256r1"));
            KeyPair pair = generator.generateKeyPair();
            byte[] der = pair.getPublic().getEncoded();
            byte[] pad = Arrays.copyOfRange(der, der.length - 65, der.length);
            System.arraycopy(host, 0, der, der.length - 65, 65);
            KeyAgreement agreement = KeyAgreement.getInstance("ECDH");
            agreement.init(pair.getPrivate());
            agreement.doPhase(KeyFactory.getInstance("EC").generatePublic(new X509EncodedKeySpec(der)), true);
            byte[] secret = agreement.generateSecret();
            c.getOutputStream().write(pad);
            byte[] hash = digest("PtrRelay-code-1", secret, host, pad);
            SecretKeySpec key = new SecretKeySpec(digest("PtrRelay-info-1", secret, host, pad), "AES");
            StringBuilder code = new StringBuilder();
            for (int i = 0; i < 6; i++) code.append(String.format("%02X", hash[i]));
            post(id, () -> {
                info.setText("请核对主机验证码");
                dialog = new AlertDialog.Builder(owner).setTitle("核对验证码  " + code)
                    .setMessage("仅在主机显示相同验证码时发送分辨率与 DPI。")
                    .setNegativeButton("取消", (d, n) -> finish("已取消同步"))
                    .setOnCancelListener(d -> finish("已取消同步"))
                    .setPositiveButton("一致，发送", (d, n) -> {
                        DisplayMetrics m = new DisplayMetrics();
                        owner.getWindowManager().getDefaultDisplay().getRealMetrics(m);
                        new Thread(() -> send(id, c, key, m)).start();
                    }).show();
            });
        } catch (Exception e) { post(id, () -> finish("主机握手中断，请重新发布并核对版本")); }
    }

    private void send(int id, Socket c, SecretKeySpec key, DisplayMetrics m) {
        try {
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.ENCRYPT_MODE, key);
            c.getOutputStream().write(cipher.getIV());
            c.getOutputStream().write(cipher.doFinal(ByteBuffer.allocate(7).put((byte)2)
                    .putShort((short)m.widthPixels).putShort((short)m.heightPixels)
                    .putShort((short)m.densityDpi).array()));
            if (c.getInputStream().read() != 1) throw new IOException();
            post(id, () -> finish("仅屏幕尺寸已同步。键鼠需在主机选择自动或仅蓝牙并完成连接。"));
        } catch (Exception e) { post(id, () -> finish("同步中断，请重新发布主机")); }
    }
}
