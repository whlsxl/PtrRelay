import android.content.ClipData;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.IBinder;
import android.system.Os;
import android.system.OsConstants;
import android.util.DisplayMetrics;
import android.view.Display;
import java.io.*;
import java.lang.reflect.Method;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;

/** Single-session ADB companion. Only the localabstract reverse socket is used. */
public final class PtrRelay {
    private static final int CREATE2 = 11, INPUT2 = 12;

    static byte[] event(int command, byte[] body) throws IOException {
        if (body.length == 0 || body.length > 4096 || (command != 1 && command != 2))
            throw new IOException("Invalid HID request");
        int header = command == 1 ? 280 : 6;
        ByteBuffer packet = ByteBuffer.allocate(header + body.length).order(ByteOrder.nativeOrder());
        if (command == 1) {
            packet.putInt(CREATE2).put("PtrRelay".getBytes(StandardCharsets.US_ASCII));
            packet.position(260);
            packet.putShort((short) body.length).putShort((short) 6);
        } else {
            packet.putInt(INPUT2).putShort((short) body.length);
        }
        packet.position(header);
        return packet.put(body).array();
    }

    // app_process has no Activity. Unsupported system versions keep manual sizing.
    private static String display() {
        try {
            Class<?> manager = Class.forName("android.hardware.display.DisplayManagerGlobal");
            Object service = manager.getMethod("getInstance").invoke(null);
            Display screen = (Display) manager.getMethod("getRealDisplay", int.class).invoke(service, 0);
            DisplayMetrics m = new DisplayMetrics();
            screen.getRealMetrics(m);
            return "display:" + m.widthPixels + " " + m.heightPixels + " " + m.densityDpi;
        } catch (Exception unavailable) {
            return null;
        }
    }

    private static boolean paste(byte[] bytes) {
        try {
            Class<?> services = Class.forName("android.os.ServiceManager");
            Object token = services.getMethod("getService", String.class).invoke(null, "clipboard");
            Class<?> stub = Class.forName("android.content.IClipboard$Stub");
            Object api = stub.getMethod("asInterface", IBinder.class).invoke(null, token);
            for (Method setter : Class.forName("android.content.IClipboard").getMethods()) {
                if (!"setPrimaryClip".equals(setter.getName())) continue;
                Class<?>[] signature = setter.getParameterTypes();
                Object[] params = new Object[signature.length];
                params[0] = ClipData.newPlainText("PtrRelay", new String(bytes, StandardCharsets.UTF_8));
                params[1] = "com.android.shell";
                for (int i = 2; i < signature.length; ++i) {
                    if (signature[i] == Integer.TYPE) params[i] = 0;
                    else if (signature[i] == Boolean.TYPE) params[i] = false;
                    else if (signature[i] != String.class) return false;
                }
                setter.invoke(api, params);
                return new ProcessBuilder("/system/bin/input", "keyevent", "279").start().waitFor() == 0;
            }
        } catch (Exception unavailable) {
            // Clipboard data and framework exceptions must stay off the wire.
        }
        return false;
    }

    public static void main(String[] args) throws Exception {
        if (args.length != 1 || !args[0].matches("[A-Za-z0-9._:%\\[\\]\\-]+")) return;
        try (LocalSocket socket = new LocalSocket()) {
            socket.connect(new LocalSocketAddress("ptrrelay", LocalSocketAddress.Namespace.ABSTRACT));
            PrintWriter replies = new PrintWriter(new OutputStreamWriter(
                    socket.getOutputStream(), StandardCharsets.UTF_8), true);
            DataInputStream input = new DataInputStream(socket.getInputStream());
            replies.println("device_id:" + args[0]);
            String initial = display();
            if (initial != null) replies.println(initial);
            Thread watcher = new Thread(() -> {
                String previous = initial;
                try {
                    while (!Thread.currentThread().isInterrupted()) {
                        Thread.sleep(1500);
                        String current = display();
                        if (current != null && !current.equals(previous)) {
                            replies.println(current);
                            if (replies.checkError()) return;
                            previous = current;
                        }
                    }
                } catch (InterruptedException done) {
                    // The session ended.
                }
            }, "PtrRelay-display");
            watcher.setDaemon(true);
            if (initial != null) watcher.start();
            FileDescriptor hid = null;
            try {
                while (true) {
                    int length = input.readInt();
                    if (length < 2 || length > 65538) return;
                    int op = input.readUnsignedByte();
                    if (input.readUnsignedByte() != 1) return;
                    byte[] body = new byte[length - 2];
                    input.readFully(body);
                    if (op == 3 || op == 4) return;
                    if (op == 5) {
                        replies.println(paste(body) ? "paste:ok" : "paste:error");
                        continue;
                    }
                    byte[] report = event(op, body);
                    if (op == 1 && hid == null)
                        hid = Os.open("/dev/uhid", OsConstants.O_RDWR, 0);
                    if (hid == null || Os.write(hid, report, 0, report.length) != report.length) return;
                }
            } catch (EOFException disconnected) {
                // Desktop closed its connection.
            } finally {
                watcher.interrupt();
                if (hid != null) Os.close(hid);
            }
        }
    }
}
