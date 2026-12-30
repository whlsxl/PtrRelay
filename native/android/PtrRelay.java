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
    private static volatile DisplayMetrics metrics;
    private static String display() {
        try {
            Class<?> manager = Class.forName("android.hardware.display.DisplayManagerGlobal");
            Object service = manager.getMethod("getInstance").invoke(null);
            Display screen = (Display) manager.getMethod("getRealDisplay", int.class).invoke(service, 0);
            DisplayMetrics m = new DisplayMetrics();
            screen.getRealMetrics(m);
            DisplayMetrics old = metrics;
            if (old == null || old.widthPixels != m.widthPixels ||
                    old.heightPixels != m.heightPixels || old.densityDpi != m.densityDpi)
                metrics = m;
            return "display:" + m.widthPixels + " " + m.heightPixels + " " + m.densityDpi;
        } catch (Exception unavailable) {
            return null;
        }
    }

    private static Object service(String name, String iface) throws Exception {
        Object token = Class.forName("android.os.ServiceManager")
                .getMethod("getService", String.class).invoke(null, name);
        return Class.forName(iface + "$Stub").getMethod("asInterface", IBinder.class)
                .invoke(null, token);
    }

    private static final class Clips {
        private final java.util.Map<String, Method> methods = new java.util.HashMap<>();
        private Object api;
        private long last;
        private volatile boolean watching;
        private Object window;
        private Method locked;

        private synchronized boolean unlocked() throws Exception {
            if (window == null) {
                window = service("window", "android.view.IWindowManager");
                locked = Class.forName("android.view.IWindowManager").getMethod("isKeyguardLocked");
            }
            return Boolean.FALSE.equals(locked.invoke(window));
        }

        private Object call(String name, ClipData value) throws Exception {
            if (api == null) {
                api = service("clipboard", "android.content.IClipboard");
                for (Method m : Class.forName("android.content.IClipboard").getMethods())
                    methods.put(m.getName(), m);
            }
            Method method = methods.get(name);
            Class<?>[] types = method.getParameterTypes();
            Object[] params = new Object[types.length];
            int i = 0;
            if (value != null) params[i++] = value;
            params[i++] = "com.android.shell";
            for (; i < types.length; i++) {
                if (types[i] == Integer.TYPE) params[i] = 0;
                else if (types[i] == Boolean.TYPE) params[i] = false;
                else if (types[i] != String.class) throw new IOException();
            }
            return method.invoke(api, params);
        }

        synchronized boolean write(byte[] bytes, boolean paste) {
            if (bytes.length == 0 || bytes.length > 65536 || (!paste && !watching)) return false;
            try {
                if (!unlocked()) return false;
                String text = new String(bytes, StandardCharsets.UTF_8);
                call("setPrimaryClip", ClipData.newPlainText("PtrRelay", text));
                return !paste || new ProcessBuilder("/system/bin/input", "keyevent", "279")
                        .start().waitFor() == 0;
            } catch (Exception unsupported) {
                return false;
            }
        }

        synchronized void watch(boolean on, PrintWriter replies) {
            watching = on;
            last = -1;
            poll(replies);
        }

        synchronized void poll(PrintWriter replies) {
            if (!watching) return;
            try {
                if (!unlocked()) {
                    last = -1;
                    return;
                }
                android.content.ClipDescription desc =
                        (android.content.ClipDescription) call("getPrimaryClipDescription", null);
                long stamp = desc == null ? 0 : desc.getTimestamp();
                long previous = last;
                if (previous < 0 || desc == null) {
                    last = stamp;
                    return;
                }
                if (previous == stamp) return;
                if ("PtrRelay".equals(desc.getLabel()) ||
                    (!desc.hasMimeType("text/plain") && !desc.hasMimeType("text/html")) ||
                    (desc.getExtras() != null && desc.getExtras().getBoolean(
                            "android.content.extra.IS_SENSITIVE"))) {
                    last = stamp;
                    return;
                }
                ClipData data = (ClipData) call("getPrimaryClip", null);
                // A new description may become visible before the data is readable.
                // Retry next poll and never acknowledge the wrong generation.
                if (data == null || data.getDescription().getTimestamp() != stamp) return;
                last = stamp;
                if (data.getItemCount() != 1) return;
                CharSequence raw = data.getItemAt(0).getText();
                if (raw == null || raw.length() == 0 || raw.length() > 65536) return;
                byte[] payload = raw.toString().getBytes(StandardCharsets.UTF_8);
                if (payload.length <= 65536)
                    replies.println("clip:" + android.util.Base64.encodeToString(
                            payload, android.util.Base64.NO_WRAP));
            } catch (Exception denied) {
                watching = false;
                replies.println("clip-error");
            }
        }
    }

    // Only the system cursor on the primary display is queried. Keep ordinary
    // UHID motion if the platform lacks cursor feedback or it is unavailable.
    private static final class Cursor {
        private Object input;
        private Method position;
        private DisplayMetrics display;
        private double aimX, aimY, sx, sy, gain;
        private int previousX, previousY;
        private float fromX, fromY;

        Cursor() {
            try {
                input = service("input", "android.hardware.input.IInputManager");
                position = Class.forName("android.hardware.input.IInputManager")
                        .getMethod("getCursorPositionInLogicalDisplay", int.class);
            } catch (Exception unavailable) {
                position = null;
            }
        }

        private android.graphics.PointF read() {
            try {
                return (android.graphics.PointF) position.invoke(input, 0);
            } catch (Exception unsupported) {
                position = null;
                return null;
            }
        }

        private void move(FileDescriptor fd, int x, int y) throws Exception {
            byte[] report = event(2, new byte[]{2, 0, (byte)x, (byte)y, 0});
            if (Os.write(fd, report, 0, report.length) != report.length)
                throw new IOException("Incomplete mouse report");
        }

        // A keepalive may arrive together with the landing request. It must
        // not truncate alignment, but queued input should get the next turn.
        private boolean pendingInput(DataInputStream stream) throws IOException {
            int waiting = stream.available();
            if (waiting == 0) return false;
            if (waiting != 7) return true;
            stream.mark(7);
            try {
                return stream.readInt() != 3 || stream.readUnsignedByte() != 9 ||
                        stream.readUnsignedByte() != 1 || stream.readUnsignedByte() != 1;
            } finally {
                stream.reset();
            }
        }

        // InputReader applies UHID asynchronously. Wait for actual movement
        // instead of sleeping a full frame across several correction steps.
        private android.graphics.PointF feedback(android.graphics.PointF before) {
            long end = System.nanoTime() + 3_000_000L;
            android.graphics.PointF point;
            do {
                java.util.concurrent.locks.LockSupport.parkNanos(250_000L);
                point = read();
                if (point == null || before == null || point.x != before.x || point.y != before.y)
                    break;
            } while (System.nanoTime() < end);
            return point;
        }

        boolean align(FileDescriptor fd, byte[] body, DataInputStream stream) throws Exception {
            display = null;
            DisplayMetrics m = metrics;
            if (m == null || fd == null || body.length != 8) return false;
            ByteBuffer packet = ByteBuffer.wrap(body);
            int x = packet.getShort() & 65535, y = packet.getShort() & 65535;
            int w = packet.getShort() & 65535, h = packet.getShort() & 65535;
            if (w < 2 || h < 2 || x >= w || y >= h) return false;
            int tx = Math.round(x * (m.widthPixels - 1f) / (w - 1));
            int ty = Math.round(y * (m.heightPixels - 1f) / (h - 1));
            int edgeX = x == 0 ? -127 : x == w - 1 ? 127 : 0;
            int edgeY = y == 0 ? -127 : y == h - 1 ? 127 : 0;
            // The pointer may be hidden or uninitialized after leaving the tablet.
            // Wake it toward the entry edge, never toward the middle.
            android.graphics.PointF point = position == null ? null : read();
            if ((edgeX | edgeY) != 0) {
                boolean near = point != null && (edgeX == 0 || Math.abs(tx - point.x) < 127)
                        && (edgeY == 0 || Math.abs(ty - point.y) < 127);
                // A large outward report accelerates the following movement
                // along the seam even when the cursor is already clamped.
                if (near) {
                    if (edgeX != 0) edgeX = (int)Math.copySign(Math.min(127, Math.ceil(Math.abs(tx - point.x)) + 1), edgeX);
                    if (edgeY != 0) edgeY = (int)Math.copySign(Math.min(127, Math.ceil(Math.abs(ty - point.y)) + 1), edgeY);
                }
                int count = near ? 1 : 6;
                for (int i = 0; i < count; ++i) move(fd, edgeX, edgeY);
                if (position != null) {
                    if (near) {
                        // A clamped axis may already be at its destination.
                        java.util.concurrent.locks.LockSupport.parkNanos(350_000L);
                        point = read();
                    } else {
                        Thread.sleep(1);
                        point = read();
                    }
                }
                if (point == null) {
                    int span = edgeX != 0 ? m.widthPixels : m.heightPixels;
                    for (int i = count; i < Math.min(64, span / 127 + 1); ++i)
                        move(fd, edgeX, edgeY);
                    return false;
                }
            }
            if (point == null) return false;
            gain = Math.max(1., m.densityDpi / 160.);
            sx = (m.widthPixels - 1.) / (w - 1);
            sy = (m.heightPixels - 1.) / (h - 1);
            aimX = tx;
            aimY = ty;
            previousX = previousY = 0;
            long start = android.os.SystemClock.uptimeMillis();
            int fineSteps = 0;
            double lastDx = 0, lastDy = 0;
            boolean settled = false;
            for (int step = 0; step < 24 && metrics == m; step++) {
                double dx = tx - point.x, dy = ty - point.y;
                double error = Math.max(Math.abs(dx), Math.abs(dy));
                if (error <= 1) break;
                // A single HID count may cover multiple pixels. Do not oscillate
                // indefinitely between the two nearest reachable positions.
                if (error < 3 && ++fineSteps > 12) break;
                // When input is queued, allow a few fine corrections but
                // do not trap the next real movement behind a slow reader.
                long elapsed = android.os.SystemClock.uptimeMillis() - start;
                if (elapsed >= 32 || ((elapsed >= 10 || fineSteps >= 5) && pendingInput(stream)))
                    break;
                // After an overshoot a single count can still travel many
                // pixels. Let the velocity estimate settle before reversing.
                if (!settled && error < 13 && gain > 4 &&
                        (dx * lastDx < 0 || dy * lastDy < 0) && !pendingInput(stream)) {
                    settled = true;
                    java.util.concurrent.locks.LockSupport.parkNanos(900_000L);
                }
                lastDx = dx;
                lastDy = dy;
                int mx = step(dx, gain), my = step(dy, gain);
                move(fd, mx, my);
                android.graphics.PointF next = feedback(point);
                if (next == null) return false;
                double ratio = Math.hypot(next.x - point.x, next.y - point.y) / Math.hypot(mx, my);
                if (ratio > 0) gain = Math.max(1., Math.min(12., ratio));
                point = next;
            }
            if (metrics != m) return false;
            display = m;
            gain = Math.max(1., m.densityDpi / 160.);
            boolean exact = Math.max(Math.abs(tx - point.x), Math.abs(ty - point.y)) <= 1;
            if (!exact) {
                aimX = point.x;
                aimY = point.y;
            }
            return exact;
        }

        // Logical coordinates can saturate before Android acceleration has
        // carried the real cursor to the edge. Correct only the saturated axes.
        void edge(FileDescriptor fd, byte[] body, DataInputStream stream) throws Exception {
            DisplayMetrics m = metrics;
            if (m == null || fd == null || body.length != 8) return;
            ByteBuffer packet = ByteBuffer.wrap(body);
            int x = packet.getShort() & 65535, y = packet.getShort() & 65535;
            int w = packet.getShort() & 65535, h = packet.getShort() & 65535;
            if (w < 2 || h < 2 || x >= w || y >= h) return;
            int dx = x == 0 ? -127 : x == w-1 ? 127 : 0;
            int dy = y == 0 ? -127 : y == h-1 ? 127 : 0;
            if (dx != 0) { aimX = dx < 0 ? 0 : m.widthPixels-1; previousX = 0; }
            if (dy != 0) { aimY = dy < 0 ? 0 : m.heightPixels-1; previousY = 0; }
            for (int i = 0; i < 6 && metrics == m && (dx != 0 || dy != 0); i++) {
                android.graphics.PointF point = position == null ? null : read();
                if (point != null) {
                    if (Math.abs(aimX - point.x) < 1) dx = 0;
                    if (Math.abs(aimY - point.y) < 1) dy = 0;
                    if (dx == 0 && dy == 0) break;
                }
                move(fd, dx, dy);
                if (stream.available() > 0 || point == null) break;
                Thread.sleep(2);
            }
        }

        // A late wireless burst should not hold a following key or reversal
        // behind a fixed sleep. Resume when InputReader catches up or new
        // traffic arrives, with a short deadline if feedback is unavailable.
        void awaitBurst(DataInputStream stream) throws IOException {
            if (stream.available() != 0) return;
            long end = System.nanoTime() + 1_500_000L;
            do {
                java.util.concurrent.locks.LockSupport.parkNanos(250_000L);
                if (stream.available() != 0) return;
                if (display == null || display != metrics) return;
                android.graphics.PointF p = read();
                if (p == null || p.x != fromX || p.y != fromY) return;
            } while (System.nanoTime() < end);
        }

        // Integrate logical deltas, including the desktop speed preference.
        // Correct the next HID report from measured travel rather than applying
        // a second density multiplier on top of Android mouse acceleration.
        void steer(byte[] b) {
            if (display == null || display != metrics || b.length != 5 || b[0] != 2 ||
                    (b[2] == 0 && b[3] == 0)) return;
            android.graphics.PointF p = read();
            if (p == null) {
                display = null;
                return;
            }
            // A burst from the wireless tunnel can arrive before the last
            // UHID report has reached InputReader. Do not pay the same
            // distance twice while waiting for the cursor to catch up.
            boolean stale = p.x == fromX && p.y == fromY;
            double distance = Math.hypot(previousX, previousY);
            if (distance >= 1) {
                double observed = Math.hypot(p.x - fromX, p.y - fromY) / distance;
                if (observed >= .5 && observed <= 12)
                    gain = gain * .4 + observed * .6;
            }
            aimX = Math.max(0, Math.min(display.widthPixels - 1, aimX + b[2] * sx));
            aimY = Math.max(0, Math.min(display.heightPixels - 1, aimY + b[3] * sy));
            fromX = p.x;
            fromY = p.y;
            // Delayed feedback must not make the cursor travel backwards.
            // Discard the old target on an actual direction change.
            if (b[2] * previousX < 0) aimX = Math.max(0, Math.min(display.widthPixels-1, p.x+b[2]*sx));
            if (b[3] * previousY < 0) aimY = Math.max(0, Math.min(display.heightPixels-1, p.y+b[3]*sy));
            double dx = stale && previousX * b[2] > 0 ? b[2] * sx : aimX - p.x;
            double dy = stale && previousY * b[3] > 0 ? b[3] * sy : aimY - p.y;
            previousX = dx * b[2] > 0 ? steerStep(dx) : 0;
            previousY = dy * b[3] > 0 ? steerStep(dy) : 0;
            b[2] = (byte) previousX;
            b[3] = (byte) previousY;
        }

        private int steerStep(double pixels) {
            double n = pixels / gain;
            // Soften the transition into the accelerated range.
            if (Math.abs(n) > 16) n = Math.copySign(16 + (Math.abs(n) - 16) * .38, n);
            return (int) Math.max(-127, Math.min(127, Math.round(n)));
        }

        private static int step(double error, double gain) {
            if (Math.abs(error) <= 1) return 0;
            int magnitude = Math.max(1, Math.min(127, (int)Math.round(Math.abs(error) / gain)));
            return error < 0 ? -magnitude : magnitude;
        }
    }

    public static void main(String[] args) throws Exception {
        if (args.length != 1 || !args[0].matches("[A-Za-z0-9._:%\\[\\]\\-]+")) return;
        // ADB may run as root on development builds. Use the shell identity
        // expected by ClipboardService and retain the ADB supplementary groups.
        if (Os.getuid() == 0) Os.setuid(2000);
        try (LocalSocket socket = new LocalSocket()) {
            socket.connect(new LocalSocketAddress("ptrrelay", LocalSocketAddress.Namespace.ABSTRACT));
            PrintWriter replies = new PrintWriter(new OutputStreamWriter(
                    socket.getOutputStream(), StandardCharsets.UTF_8), true);
            DataInputStream input = new DataInputStream(new BufferedInputStream(socket.getInputStream(), 16384));
            replies.println("device_id:" + args[0]);
            Clips clips = new Clips();
            Cursor cursor = new Cursor();
            String initial = display();
            if (initial != null) replies.println(initial);
            replies.println("pong");
            Thread watcher = new Thread(() -> {
                String previous = initial;
                int count = 0;
                try {
                    while (!Thread.currentThread().isInterrupted()) {
                        Thread.sleep(350);
                        clips.poll(replies);
                        if (++count % 4 != 0) continue;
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
            watcher.start();
            try {
                android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_DISPLAY);
            } catch (SecurityException ignored) {
                // Some shell identities cannot raise scheduling priority.
            }
            FileDescriptor hid = null;
            long releaseSpaceAt = 0;
            boolean nativeSession = false;
            int shortcut = 0;
            try {
                while (true) {
                    int length = input.readInt();
                    if (length < 2 || length > 65538) return;
                    int op = input.readUnsignedByte();
                    if (input.readUnsignedByte() != 1) return;
                    byte[] body = new byte[length - 2];
                    input.readFully(body);
                    if (op == 3 || op == 4) return;
                    if (op == 9) {
                        // Only native clients negotiate the short lease. A stalled
                        // desktop must not leave a held key on a live ADB tunnel.
                        if (!nativeSession && body.length == 1 && body[0] == 1) {
                            socket.setSoTimeout(1600);
                            nativeSession = true;
                        }
                        replies.println("pong");
                        continue;
                    }
                    // Explicit recovery only. Android can keep its global lock
                    // bit even after a UHID keyboard has been disconnected.
                    if (op == 11 && body.length == 0 && nativeSession) {
                        if (hid != null && android.os.Build.VERSION.SDK_INT >= 33 && clips.unlocked()) {
                            Process toggle = new ProcessBuilder("/system/bin/input", "keycombination", "117", "57").start();
                            if (!toggle.waitFor(500, java.util.concurrent.TimeUnit.MILLISECONDS)) {
                                toggle.destroyForcibly();
                                return;
                            }
                        }
                        continue;
                    }
                    if (op == 10) {
                        cursor.edge(hid, body, input);
                        continue;
                    }
                    if (op == 8) {
                        replies.println(cursor.align(hid, body, input) ? "cursor:ok" : "cursor:relative");
                        continue;
                    }
                    if (op == 6) {
                        clips.watch(body.length == 1 && body[0] == 1, replies);
                        continue;
                    }
                    if (op == 7) {
                        if (!clips.write(body, false)) replies.println("clip-error");
                        continue;
                    }
                    if (op == 5) {
                        replies.println(clips.write(body, true) ? "paste:ok" : "paste:error");
                        continue;
                    }
                    if (op == 2 && body.length == 5 && body[0] == 2 && body[1] == 0 &&
                            body[4] == 0 && (body[2] != 0 || body[3] != 0)) {
                        // Merge only adjacent, complete, button-free mouse moves.
                        // Never read ahead across a key, wheel, release or click.
                        int merged = 1;
                        for (int i = 0; i < 24 && input.available() >= 11; ++i) {
                            input.mark(11);
                            if (input.readInt() != 7 || input.readUnsignedByte() != 2 ||
                                    input.readUnsignedByte() != 1 || input.readUnsignedByte() != 2 ||
                                    input.readUnsignedByte() != 0) {
                                input.reset();
                                break;
                            }
                            int dx = input.readByte(), dy = input.readByte();
                            int nx = body[2] + dx, ny = body[3] + dy;
                            if (input.readByte() != 0 || (dx == 0 && dy == 0) ||
                                    dx * body[2] < 0 || dy * body[3] < 0 ||
                                    Math.abs(nx) > 127 || Math.abs(ny) > 127) {
                                input.reset();
                                break;
                            }
                            ++merged;
                            body[2] = (byte)nx;
                            body[3] = (byte)ny;
                        }
                        // Split an isolated burst into at most two updates.
                        // Never wait behind queued keys, clicks, or another move.
                        if (merged > 1 && input.available() == 0 && hid != null &&
                                (Math.abs(body[2]) >= 4 || Math.abs(body[3]) >= 4)) {
                            byte[] first = body.clone();
                            first[2] /= 2;
                            first[3] /= 2;
                            body[2] -= first[2];
                            body[3] -= first[3];
                            cursor.steer(first);
                            cursor.move(hid, first[2], first[3]);
                            cursor.awaitBurst(input);
                        }
                        cursor.steer(body);
                    }
                    // Some Android IMEs consume physical Ctrl+C, and Command
                    // is a system modifier. Only translate single editing chords
                    // on native sessions with explicit clipboard opt-in.
                    if (nativeSession && op == 2 && body.length == 9 && body[0] == 1) {
                        int key = body[3];
                        if (shortcut != 0 && key != shortcut) shortcut = 0;
                        if (clips.watching && hid != null && (body[1] == 1 || body[1] == 8) &&
                                (key == 4 || key == 6) && body[4] == 0 &&
                                android.os.Build.VERSION.SDK_INT >= 33) {
                            if (shortcut == key) continue;
                            shortcut = key;
                            byte[] up = event(2, new byte[]{1,0,0,0,0,0,0,0,0});
                            if (Os.write(hid, up, 0, up.length) != up.length) return;
                            if (!clips.unlocked()) continue;
                            Process edit = key == 4
                                    ? new ProcessBuilder("/system/bin/input", "keycombination", "113", "29").start()
                                    : new ProcessBuilder("/system/bin/input", "keyevent", "278").start();
                            if (!edit.waitFor(500, java.util.concurrent.TimeUnit.MILLISECONDS)) {
                                edit.destroyForcibly();
                                return;
                            }
                            if (edit.exitValue() == 0) {
                                if (key == 6) clips.poll(replies);
                                continue;
                            }
                        }
                    }
                    // Two reports from one ADB burst can have the same Android
                    // event time. Keep a short local gap before releasing space
                    // so the IME can dispatch the down event first.
                    if (op == 2 && body.length == 9 && body[0] == 1) {
                        boolean space = false;
                        for (int i = 3; i < 9; i++) space |= body[i] == 44;
                        long now = android.os.SystemClock.uptimeMillis();
                        if (!space && releaseSpaceAt > now) Thread.sleep(releaseSpaceAt - now);
                        releaseSpaceAt = space ? now + 12 : 0;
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
