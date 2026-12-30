package io.github.whlsxl.ptrrelay;

import android.accessibilityservice.AccessibilityService;
import android.accessibilityservice.AccessibilityServiceInfo;
import android.view.InputDevice;
import android.view.MotionEvent;
import android.view.accessibility.AccessibilityEvent;

// Diagnostic only. No window content, keys, persistent coordinates or network.
public final class PointerProbe extends AccessibilityService {
    static volatile String result = "未测试";
    private final android.os.Handler handler = new android.os.Handler(android.os.Looper.getMainLooper());
    private int samples;
    private float firstX, firstY;
    private boolean changed, running;

    @Override protected void onServiceConnected() {
        if (android.os.Build.VERSION.SDK_INT < 34 || running) { disableSelf(); return; }
        running = true;
        result = "正在测试，8 秒后停止";
        handler.postDelayed(this::finish, 8000);
        AccessibilityServiceInfo info = getServiceInfo();
        if (info == null) { finish(); return; }
        info.setMotionEventSources(InputDevice.SOURCE_MOUSE);
        setServiceInfo(info);
    }

    @Override public void onMotionEvent(MotionEvent e) {
        if (!running || !e.isFromSource(InputDevice.SOURCE_MOUSE)) return;
        float x = e.getRawX(), y = e.getRawY();
        if (!Float.isFinite(x) || !Float.isFinite(y)) return;
        if (samples++ == 0) { firstX = x; firstY = y; }
        if (x != firstX || y != firstY) changed = true;
    }

    private void finish() {
        if (!running) return;
        running = false;
        result = "收到鼠标事件 " + samples + " 次 · " + (changed ? "坐标发生变化" : "未观察到坐标变化");
        firstX = firstY = 0;
        handler.removeCallbacksAndMessages(null);
        try {
            AccessibilityServiceInfo info = getServiceInfo();
            if (info != null) { info.setMotionEventSources(0); setServiceInfo(info); }
        } finally { disableSelf(); }
    }

    @Override public void onAccessibilityEvent(AccessibilityEvent e) {}
    @Override public void onInterrupt() { finish(); }
    @Override public void onDestroy() { finish(); super.onDestroy(); }
    @Override protected void dump(java.io.FileDescriptor fd, java.io.PrintWriter out, String[] args) {
        out.println("Mouse samples=" + samples + " changed=" + changed + " running=" + running);
    }
}
