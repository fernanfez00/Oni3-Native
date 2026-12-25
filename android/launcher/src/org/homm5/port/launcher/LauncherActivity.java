package org.homm5.port.launcher;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.graphics.Typeface;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import java.io.File;
import java.util.List;

/** The home-screen entry: one card per distribution (game folder, Play), built from assets/launcher/port.json.
 *  Texture conversion, renderer probing and GOG import are not part of this base. */
public final class LauncherActivity extends Activity {
    private PortHooks hooks = new PortHooks() { };
    private LinearLayout list;
    private Spec spec;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        spec = Spec.get(this);
        hooks = loadHooks(spec.hooksClass());
        try {
            hooks.migrate(this);
        } catch (RuntimeException e) {
            android.util.Log.w(spec.label(), "migrate: " + e);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(Color.parseColor("#0A1018"));
        list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (16 * getResources().getDisplayMetrics().density);
        list.setPadding(pad, pad * 2, pad, pad);
        scroll.addView(list);
        setContentView(scroll);
        String autostart = getIntent().getStringExtra(Launch.EXTRA_AUTOSTART);
        build();
        if (autostart != null && spec.distribution(autostart) != null) play(autostart);
    }

    @Override protected void onNewIntent(Intent intent) {
        super.onNewIntent(intent);
        setIntent(intent);
        String autostart = intent.getStringExtra(Launch.EXTRA_AUTOSTART);
        if (autostart != null && spec.distribution(autostart) != null) play(autostart);
    }

    @Override protected void onResume() {
        super.onResume();
        if (list != null) build();
    }

    private static PortHooks loadHooks(String name) {
        if (name == null || name.isEmpty()) return new PortHooks() { };
        try {
            return (PortHooks) Class.forName(name).getDeclaredConstructor().newInstance();
        } catch (ReflectiveOperationException | ClassCastException e) {
            android.util.Log.w("launcher", "hooks " + name + ": " + e);
            return new PortHooks() { };
        }
    }

    private String language() {
        String chosen = Launch.prefs(this).getString("language", null);
        return chosen != null ? chosen : getResources().getConfiguration().getLocales().get(0).getLanguage();
    }

    private TextView text(String value, int sp, boolean bold, String color) {
        TextView view = new TextView(this);
        view.setText(value);
        view.setTextSize(sp);
        view.setTextColor(Color.parseColor(color));
        if (bold) view.setTypeface(Typeface.DEFAULT_BOLD);
        return view;
    }

    private void build() {
        list.removeAllViews();
        list.addView(text(spec.label(), 28, true, "#FFFFFF"));
        String subtitle = spec.app().optString("subtitle", "");
        if (!subtitle.isEmpty()) list.addView(text(subtitle, 14, false, "#A5A5B2"));
        if (!storageGranted()) {
            Button access = new Button(this);
            access.setText("Grant file access");
            access.setOnClickListener(v -> requestStorage());
            list.addView(access);
        }
        for (String id : spec.ids()) list.addView(card(id));
    }

    private View card(String id) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackgroundColor(Color.parseColor("#1A2A3A"));
        int pad = (int) (12 * getResources().getDisplayMetrics().density);
        card.setPadding(pad, pad, pad, pad);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        params.topMargin = pad;
        card.setLayoutParams(params);
        card.addView(text(spec.title(id, language()), 20, true, "#EBCB7F"));
        File folder = Launch.folder(this, id, "game");
        EditText path = new EditText(this);
        path.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        path.setText(folder.getPath());
        path.setTextColor(Color.WHITE);
        path.setTextSize(13);
        card.addView(path);
        String problem = problem(id, folder);
        TextView status = text(problem != null ? problem : "Ready", 13, false, problem != null ? "#FF7D6E" : "#7FEB9B");
        card.addView(status);
        String failure = Launch.lastFailure(this, id);
        if (failure != null) card.addView(text("Last start failed: " + failure, 12, false, "#FF7D6E"));
        LinearLayout row = new LinearLayout(this);
        row.setGravity(Gravity.END);
        Button save = new Button(this);
        save.setText("Save folder");
        save.setOnClickListener(v -> {
            Launch.setFolder(this, id, "game", path.getText().toString());
            build();
        });
        Button play = new Button(this);
        play.setText("Play");
        play.setOnClickListener(v -> {
            Launch.setFolder(this, id, "game", path.getText().toString());
            play(id);
        });
        row.addView(save);
        row.addView(play);
        card.addView(row);
        return card;
    }

    /** Why the distribution cannot start, or null. */
    private String problem(String id, File folder) {
        if (!folder.isDirectory()) return "Folder not found: " + folder;
        try {
            String conflict = hooks.installationProblem(this, id, "game", folder);
            if (conflict != null) return conflict;
            List<String> missing = hooks.missing(this, id, "game", folder);
            if (!missing.isEmpty()) return "Missing: " + String.join(", ", missing);
            for (String path : spec.required(id, "game"))
                if (!new File(folder, path).isFile()) return "Missing: " + path;
        } catch (RuntimeException e) {
            return String.valueOf(e);
        }
        return null;
    }

    private void play(String id) {
        if (!storageGranted()) {
            requestStorage();
            return;
        }
        File folder = Launch.folder(this, id, "game");
        String problem = problem(id, folder);
        if (problem != null) {
            Toast.makeText(this, problem, Toast.LENGTH_LONG).show();
            return;
        }
        try {
            hooks.verifyInstallation(this, id, "game", folder);
            Intent intent = new Intent(this, Class.forName(spec.distribution(id).optString("activity")));
            intent.putExtra(Launch.EXTRA_ID, id);
            hooks.prepare(this, id, intent);
            Launch.prefs(this).edit().putString("last", id).apply();
            startActivity(intent);
        } catch (java.io.IOException | ClassNotFoundException | RuntimeException e) {
            Toast.makeText(this, String.valueOf(e), Toast.LENGTH_LONG).show();
        }
    }

    private boolean storageGranted() {
        if (!spec.app().optBoolean("allFilesAccess", false)) return true;
        if (Build.VERSION.SDK_INT >= 30) return Environment.isExternalStorageManager();
        return checkSelfPermission("android.permission.WRITE_EXTERNAL_STORAGE")
            == android.content.pm.PackageManager.PERMISSION_GRANTED;
    }

    private void requestStorage() {
        if (Build.VERSION.SDK_INT >= 30) {
            Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                Uri.parse("package:" + getPackageName()));
            try {
                startActivity(intent);
            } catch (RuntimeException e) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[] {"android.permission.READ_EXTERNAL_STORAGE",
                "android.permission.WRITE_EXTERNAL_STORAGE"}, 1);
        }
    }

    @Override public void onRequestPermissionsResult(int code, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(code, permissions, results);
        build();
    }
}
