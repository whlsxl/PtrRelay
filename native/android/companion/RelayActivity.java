package io.github.whlsxl.ptrrelay;

import android.app.Activity;
import android.os.Bundle;
import android.content.*;
import android.widget.*;
import android.view.*;
import java.nio.charset.StandardCharsets;

public final class RelayActivity extends Activity {
    private EditText field;
    private TextView status;
    private LinearLayout panel;
    private ClipboardManager clipboard;

    private TextView label(String text, int size) {
        TextView view = new TextView(this);
        view.setTextSize(size);
        view.setText(text);
        panel.addView(view);
        return view;
    }

    private void button(String title, Runnable action) {
        Button b = new Button(this);
        b.setText(title);
        b.setOnClickListener(v -> action.run());
        panel.addView(b);
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        clipboard = getSystemService(ClipboardManager.class);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        int pad = Math.round(32 * getResources().getDisplayMetrics().density);
        panel.setPadding(pad, pad * 2, pad, pad * 2);
        ScrollView scroll = new ScrollView(this);
        scroll.addView(panel);
        setContentView(scroll);
        label("PtrRelay", 30);
        label("文本中转  ·  请在 Mac 设备详情中开启剪贴板同步", 16);
        field = new EditText(this);
        field.setHint("在这里输入中文，或从其他应用分享纯文本");
        field.setMinLines(3);
        field.setGravity(Gravity.TOP);
        field.setSaveEnabled(false);
        panel.addView(field);
        if (Intent.ACTION_SEND.equals(getIntent().getAction())) {
            String shared = getIntent().getStringExtra(Intent.EXTRA_TEXT);
            if (shared != null) field.setText(shared);
        }
        button("复制到平板剪贴板", () -> {
            String text = field.getText().toString();
            if (!valid(text)) return;
            clipboard.setPrimaryClip(ClipData.newPlainText("PtrRelay Pad", text));
            status.setText("已复制。开启同步后会发送到 Mac。");
        });
        button("读取平板剪贴板", () -> {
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
        button("清空输入框", () -> field.setText(""));
        status = label("内容仅保留在当前窗口。请勿输入密码或验证码。", 14);
        field.requestFocus();
    }

    private boolean valid(String text) {
        if (text.isEmpty() || text.indexOf(0) >= 0 || text.getBytes(StandardCharsets.UTF_8).length > 65536) {
            status.setText("仅支持 1–65536 字节的纯文本");
            return false;
        }
        return true;
    }
}
