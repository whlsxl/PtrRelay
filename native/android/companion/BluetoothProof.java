package io.github.whlsxl.ptrrelay;

import android.app.*;
import android.widget.Toast;
import android.bluetooth.*;
import android.content.Intent;
import android.os.IBinder;
import android.security.keystore.*;
import java.io.*;
import java.security.*;
import java.security.spec.ECGenParameterSpec;
import java.util.UUID;

// Only started by a user selecting a bonded device in the foreground.
public final class BluetoothProof extends Service {
    private static final UUID SERVICE = UUID.fromString("8c50a481-7c38-4dca-b98d-9edb28b37dec");
    private static final String KEY = "PtrRelay-BluetoothProof-v1";
    static volatile long keepUntil;
    static volatile long waitingUntil;
    private BluetoothDevice selected;
    static volatile String status = "未连接 · 无需开启开发者模式";
    private volatile BluetoothSocket current;
    private volatile BluetoothServerSocket listening;
    private volatile int generation;

    private void cancel() {
        generation++;
        keepUntil = 0;
        waitingUntil = 0;
        selected = null;
        BluetoothServerSocket l = listening;
        listening = null;
        if (l != null) try { l.close(); } catch (IOException ignored) {}
        BluetoothSocket s = current;
        current = null;
        close(s);
    }
    private final android.os.Handler main = new android.os.Handler(android.os.Looper.getMainLooper());
    private long deadline;

    @Override public IBinder onBind(Intent i) { return null; }

    private static KeyStore.PrivateKeyEntry identity() throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        if (!store.containsAlias(KEY)) {
            KeyPairGenerator generator = KeyPairGenerator.getInstance("EC", "AndroidKeyStore");
            generator.initialize(new KeyGenParameterSpec.Builder(KEY, KeyProperties.PURPOSE_SIGN)
                    .setAlgorithmParameterSpec(new ECGenParameterSpec("secp256r1"))
                    .setDigests(KeyProperties.DIGEST_SHA256).build());
            generator.generateKeyPair();
        }
        return (KeyStore.PrivateKeyEntry)store.getEntry(KEY, null);
    }

    private static String verify(BluetoothDevice peer) {
        int classic = BluetoothDevice.TRANSPORT_BREDR;
        if (peer.getBondState() != BluetoothDevice.BOND_BONDED || !peer.isConnected(classic))
            return "经典蓝牙已断开或未配对";
        EncryptionStatus enc = peer.getEncryptionStatus(classic);
        if (enc == null || enc.getAlgorithm() != BluetoothDevice.ENCRYPTION_ALGORITHM_AES ||
                enc.getKeySize() != 16) return "无法确认经典蓝牙 AES 128 位加密";
        BondStatus bond = peer.getBondStatus(classic);
        if (bond == null) return "系统未提供配对信息";
        if (bond.getPairingAlgorithm() != BluetoothDevice.PAIRING_ALGORITHM_SC ||
                bond.getPairingVariant() != BluetoothDevice.PAIRING_VARIANT_PASSKEY_CONFIRMATION)
            return "需要安全连接与数字确认配对";
        return null;
    }

    private static void close(BluetoothSocket s) {
        try { if (s != null) s.close(); } catch (IOException ignored) {}
    }
    private void end(String reason) {
        cancel();
        status = reason;
        stopSelf();
    }
    private final Runnable watch = new Runnable() {
        public void run() {
            if (current == null && listening == null) return;
            if (getSystemService(KeyguardManager.class).isKeyguardLocked() ||
                    checkSelfPermission(android.Manifest.permission.BLUETOOTH_CONNECT) != 0 ||
                    android.os.SystemClock.elapsedRealtime() >= deadline) {
                end("验证已中止 · 检查锁屏、权限或连接");
            } else main.postDelayed(this, 400);
        }
    };

    @Override public int onStartCommand(Intent i, int flags, int startId) {
        try {
            NotificationManager nm = getSystemService(NotificationManager.class);
            nm.createNotificationChannel(new NotificationChannel("proof", "蓝牙键鼠验证", NotificationManager.IMPORTANCE_LOW));
            PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, RelayActivity.class),
                    PendingIntent.FLAG_IMMUTABLE);
            startForeground(40, new Notification.Builder(this, "proof")
                    .setSmallIcon(android.R.drawable.stat_sys_data_bluetooth)
                    .setContentTitle("PtrRelay 蓝牙验证").setContentText("点按返回设备管理，可随时停止验证")
                    .setContentIntent(open).setOngoing(true).build());
            BluetoothDevice peer = i.getParcelableExtra("peer", BluetoothDevice.class);
            if (peer == null || peer.getBondState() != BluetoothDevice.BOND_BONDED) {
                end("请先完成系统配对");
                return START_NOT_STICKY;
            }
            // Reopening a live listener rotates its RFCOMM port. The Mac
            // may still be discovering or connecting to the original port.
            if (peer.equals(selected) && (listening != null || current != null)
                    && android.os.SystemClock.elapsedRealtime() < deadline) {
                Toast.makeText(this, listening != null ? "正在等待 Mac，请在电脑端选择「用 Pad 验证」" :
                        "验证通道已建立，无需重复连接", Toast.LENGTH_SHORT).show();
                return START_NOT_STICKY;
            }
            cancel();
            selected = peer;
            int token = generation;
            BluetoothServerSocket server = getSystemService(BluetoothManager.class).getAdapter()
                    .listenUsingRfcommWithServiceRecord("PtrRelay Verify", SERVICE);
            listening = server;
            status = "等待 Mac · 请在电脑端打开「连接已配对设备」→「用 Pad 验证」";
            waitingUntil = android.os.SystemClock.elapsedRealtime() + 115000;
            deadline = android.os.SystemClock.elapsedRealtime() + 120000;
            keepUntil = deadline;
            main.removeCallbacks(watch);
            main.post(watch);
            new Thread(() -> {
                try (BluetoothServerSocket one = server) {
                    BluetoothSocket socket = one.accept(115000);
                    main.post(() -> {
                        if (token != generation || !peer.equals(socket.getRemoteDevice())) {
                            close(socket);
                            if (token == generation) end("设备不匹配");
                            return;
                        }
                        waitingUntil = 0;
                        current = socket;
                        listening = null;
                        deadline = android.os.SystemClock.elapsedRealtime() + 8000;
                        status = "正在核验蓝牙链路…";
                        new Thread(() -> runProof(socket, peer), "PtrRelay-proof").start();
                    });
                } catch (Exception failed) {
                    main.post(() -> { if (token == generation) end("等待 Mac 超时 · 点重连后还需在 Mac 端选择「用 Pad 验证」"); });
                }
            }, "PtrRelay-accept").start();
        } catch (Exception e) { end("无法启动验证，请检查蓝牙和附近设备权限"); }
        return START_NOT_STICKY;
    }

    private void runProof(BluetoothSocket socket, BluetoothDevice peer) {
        String reason = "连接失败，请在 Mac 开启仅蓝牙模式";
        try {

            reason = "验证中断，请重新连接";
            KeyStore.PrivateKeyEntry entry = identity();
            byte[] pub = entry.getCertificate().getPublicKey().getEncoded();
            byte[] hash = MessageDigest.getInstance("SHA-256").digest(pub);
            StringBuilder code = new StringBuilder();
            for (int n = 0; n < 6; n++) code.append(String.format("%02X", hash[n]));
            DataInputStream in = new DataInputStream(socket.getInputStream());
            DataOutputStream out = new DataOutputStream(socket.getOutputStream());
            while (socket == current) {
                byte[] challenge = new byte[32];
                in.readFully(challenge);
                String error = verify(peer);
                if (error != null) { reason = error; break; }
                Signature signer = Signature.getInstance("SHA256withECDSA");
                signer.initSign(entry.getPrivateKey());
                signer.update("PtrRelay/1 BR-EDR AES128 SC".getBytes("US-ASCII"));
                signer.update(challenge);
                android.util.DisplayMetrics m = new android.util.DisplayMetrics();
                getSystemService(android.hardware.display.DisplayManager.class)
                        .getDisplay(android.view.Display.DEFAULT_DISPLAY).getRealMetrics(m);
                byte[] display = java.nio.ByteBuffer.allocate(7).put((byte) 2)
                        .putShort((short) m.widthPixels).putShort((short) m.heightPixels)
                        .putShort((short) m.densityDpi).array();
                signer.update(display);
                byte[] signature = signer.sign();
                ByteArrayOutputStream frame = new ByteArrayOutputStream();
                frame.write(display);
                frame.write(pub.length); frame.write(pub);
                frame.write(signature.length); frame.write(signature);
                if (current != socket) break;
                out.write(frame.toByteArray());
                out.flush();
                main.post(() -> {
                    if (socket != current) return;
                    deadline = android.os.SystemClock.elapsedRealtime() + 4000;
                    status = "已验证 · 蓝牙 AES-128 · 指纹 " + code;
                });
            }
        } catch (Exception e) { /* Never log addresses or session data. */ }
        final String result = reason;
        main.post(() -> { if (socket == current) end(result); });
    }

    @Override public void onDestroy() {
        main.removeCallbacksAndMessages(null);
        if (current != null || listening != null) {
            cancel();
            status = "已停止验证";
        }
        super.onDestroy();
    }
}
