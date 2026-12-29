package io.github.whlsxl.ptrrelay;

import android.app.Activity;
import android.os.Bundle;
import android.net.wifi.WifiManager;
import android.hardware.input.InputManager;
import android.provider.Settings;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.util.DisplayMetrics;
import android.content.*;
import android.widget.*;
import android.view.*;
import java.nio.charset.StandardCharsets;

public final class RelayActivity extends Activity implements InputManager.InputDeviceListener {
    private InputManager devices;
    private TextView connection, detail, device;
    private WifiManager.WifiLock wifi;
    private boolean foreground, connected;
    private CheckBox lowLatency;

    private void updateWifi() {
        if (wifi == null) return;
        boolean requested = foreground && connected && lowLatency.isChecked();
        try {
            if (requested && !wifi.isHeld()) wifi.acquire();
            if (!requested && wifi.isHeld()) wifi.release();
        } catch (RuntimeException denied) {
            lowLatency.setEnabled(false);
            lowLatency.setText("当前系统不支持低延迟请求");
        }
    }

    private int dp(int n) {
        return Math.round(n * getResources().getDisplayMetrics().density);
    }

    private LinearLayout row() {
        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        panel.addView(actions);
        return actions;
    }

    private void action(LinearLayout actions, String title, Runnable task) {
        Button b = new Button(this);
        b.setText(title);
        b.setAllCaps(false);
        b.setOnClickListener(v -> task.run());
        actions.addView(b, new LinearLayout.LayoutParams(0, -2, 1));
    }

    private void settings(String action) {
        try { startActivity(new Intent(action)); }
        catch (ActivityNotFoundException unavailable) {
            startActivity(new Intent(Settings.ACTION_SETTINGS));
        }
    }

    private void refresh() {
        String name = Settings.Global.getString(getContentResolver(), "device_name");
        device.setText(name == null || name.trim().isEmpty() ? android.os.Build.MODEL : name);
        boolean keyboard = false, mouse = false;
        for (int id : devices.getInputDeviceIds()) {
            InputDevice d = devices.getInputDevice(id);
            if (d == null || !d.getName().startsWith("PtrRelay")) continue;
            keyboard |= d.supportsSource(InputDevice.SOURCE_KEYBOARD);
            mouse |= d.supportsSource(InputDevice.SOURCE_MOUSE);
        }
        connected = mouse;
        updateWifi();
        connection.setText(keyboard && mouse ? "●  键鼠已接入" :
                keyboard || mouse ? "●  仅部分输入设备可用" : "○  等待桌面端连接");
        connection.setTextColor(Color.parseColor(keyboard && mouse ? "#167455" : "#785512"));
        DisplayMetrics m = new DisplayMetrics();
        getWindowManager().getDefaultDisplay().getRealMetrics(m);
        detail.setText("键盘 " + (keyboard ? "已连接" : "未连接") + "    鼠标 " +
                (mouse ? "已连接" : "未连接") + "    ·    " + m.widthPixels + " × " +
                m.heightPixels + "    " + m.densityDpi + " dpi");
    }

    @Override protected void onResume() {
        super.onResume();
        foreground = true;
        devices.registerInputDeviceListener(this, null);
        refresh();
    }
    @Override protected void onPause() {
        foreground = false;
        updateWifi();
        devices.unregisterInputDeviceListener(this);
        super.onPause();
    }
    @Override public void onInputDeviceChanged(int id) { refresh(); }
    @Override public void onInputDeviceAdded(int id) { refresh(); }
    @Override public void onInputDeviceRemoved(int id) { refresh(); }

    private EditText field;
    private TextView status;
    private LinearLayout panel;
    private ClipboardManager clipboard;

    private TextView label(String text, int size) {
        TextView view = new TextView(this);
        view.setTextSize(size);
        view.setTextColor(Color.parseColor("#243650"));
        view.setPadding(0, dp(5), 0, dp(5));
        view.setText(text);
        panel.addView(view);
        return view;
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        devices = getSystemService(InputManager.class);
        clipboard = getSystemService(ClipboardManager.class);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(32 * getResources().getDisplayMetrics().density);
        panel.setPadding(pad, pad * 2, pad, pad * 2);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(panel);
        setContentView(scroll);
        scroll.setBackgroundColor(Color.parseColor("#F2F6FB"));
        label("PtrRelay   /   设备管理", 16);
        device = label("", 28);
        connection = label("", 19);
        detail = label("", 15);
        if (android.os.Build.VERSION.SDK_INT >= 29) {
            WifiManager manager = getApplicationContext().getSystemService(WifiManager.class);
            if (manager != null) {
                wifi = manager.createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "PtrRelay:Mouse");
                lowLatency = new CheckBox(this);
                lowLatency.setText("前台请求低延迟 Wi-Fi · 鼠标连接时生效，可能增加耗电");
                lowLatency.setChecked(getPreferences(0).getBoolean("lowLatency", true));
                lowLatency.setOnCheckedChangeListener((button, on) -> {
                    getPreferences(0).edit().putBoolean("lowLatency", on).apply();
                    updateWifi();
                });
                panel.addView(lowLatency);
            }
        }
        LinearLayout links = row();
        action(links, "刷新", this::refresh);
        action(links, "连接设置", () -> settings(Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS));
        action(links, "键盘设置", () -> settings(Settings.ACTION_HARD_KEYBOARD_SETTINGS));
        label("开启无线调试或连接 USB，在桌面端选择 UHID 并启动服务。", 14);
        label("文本中转", 21);
        label("在 Mac 设备详情开启同步后，复制的新文本将双向传输。", 16);
        field = new EditText(this);
        field.setHint("在这里输入中文，或从其他应用分享纯文本");
        field.setMinLines(3);
        field.setMaxLines(6);
        field.setPadding(dp(14), dp(12), dp(14), dp(12));
        GradientDrawable surface = new GradientDrawable();
        surface.setColor(Color.WHITE);
        surface.setCornerRadius(dp(12));
        surface.setStroke(dp(1), Color.parseColor("#CBD7E5"));
        field.setBackground(surface);
        field.setGravity(Gravity.TOP);
        field.setSaveEnabled(false);
        panel.addView(field);
        if (getLastNonConfigurationInstance() instanceof String) {
            field.setText((String)getLastNonConfigurationInstance());
        } else if (Intent.ACTION_SEND.equals(getIntent().getAction())) {
            String shared = getIntent().getStringExtra(Intent.EXTRA_TEXT);
            if (shared != null) field.setText(shared);
        }
        LinearLayout actions = row();
        action(actions, "复制", () -> {
            String text = field.getText().toString();
            if (!valid(text)) return;
            clipboard.setPrimaryClip(ClipData.newPlainText("PtrRelay Pad", text));
            status.setText("已复制。开启同步后会发送到 Mac。");
        });
        action(actions, "粘贴", () -> {
            ClipData clip = clipboard.getPrimaryClip();
            if (clip == null || clip.getItemCount() != 1 ||
                clip.getItemAt(0).getText() == null ||
                (clip.getDescription().getExtras() != null &&
                 clip.getDescription().getExtras().getBoolean("android.content.extra.IS_SENSITIVE"))) {
                status.setText("没有可用的非敏感纯文本");
                return;
            }
            String text = clip.getItemAt(0).getText().toString();
            if (valid(text)) field.setText(text);
        });
        action(actions, "清空", () -> field.setText(""));
        status = label("内容仅保留在当前窗口。请勿输入密码或验证码。", 14);
        panel.setFocusableInTouchMode(true);
        panel.requestFocus();
    }

    @Override public Object onRetainNonConfigurationInstance() {
        return field.getText().toString();
    }

    private boolean valid(String text) {
        if (text.isEmpty() || text.indexOf(0) >= 0 || text.getBytes(StandardCharsets.UTF_8).length > 65536) {
            status.setText("仅支持 1–65536 字节的纯文本");
            return false;
        }
        return true;
    }
}
