package org.homm5.port.launcher;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.view.View;
import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;

/** The state shared by the launcher and the games it starts: each distribution's folder, language, renderer and
 *  options, kept in the "launcher_base" preferences. A game activity attaches to it through the extras of the
 *  intent the launcher started it with. */
public final class Launch {
    static final String PREFS = "launcher_base";
    static final String EXTRA_ID = "launcher.distribution", EXTRA_AUTOSTART = "launcher.autostart";

    private final Context context;
    private final String id;

    private Launch(Context context, String id) {
        this.context = context;
        this.id = id;
    }

    static SharedPreferences prefs(Context context) {
        return context.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    /** The launch the activity was started by. Throws a RuntimeException when it was not started by the launcher. */
    public static Launch attach(Activity activity) {
        String id = activity.getIntent() != null ? activity.getIntent().getStringExtra(EXTRA_ID) : null;
        if (id == null) throw new IllegalStateException("not started by the launcher");
        return new Launch(activity, id);
    }

    /** The folder of a distribution's part: the player's choice, else the part's default place. */
    public static File folder(Context context, String distribution, String part) {
        String saved = prefs(context).getString("part." + distribution + "." + part, null);
        if (saved != null && !saved.trim().isEmpty()) return new File(saved.trim());
        return Spec.get(context).defaultFolder(distribution, part);
    }

    static void setFolder(Context context, String distribution, String part, String path) {
        prefs(context).edit().putString("part." + distribution + "." + part, path.trim()).apply();
    }

    /** Takes over settings (same key names as {@link #folder}) the player has not chosen here yet. */
    public static List<String> adopt(Context context, Map<String, String> choices) {
        SharedPreferences preferences = prefs(context);
        SharedPreferences.Editor edit = preferences.edit();
        List<String> taken = new ArrayList<>();
        for (Map.Entry<String, String> choice : choices.entrySet()) {
            if (preferences.contains(choice.getKey())) continue;
            edit.putString(choice.getKey(), choice.getValue());
            taken.add(choice.getKey());
        }
        edit.apply();
        return taken;
    }

    /** The distributions whose required files are in place. */
    public static List<String> ready(Context context) {
        Spec spec = Spec.get(context);
        List<String> ready = new ArrayList<>();
        for (String distribution : spec.ids()) {
            File folder = folder(context, distribution, "game");
            boolean complete = folder.isDirectory();
            for (String path : spec.required(distribution, "game"))
                if (!new File(folder, path).isFile()) { complete = false; break; }
            if (complete) ready.add(distribution);
        }
        return ready;
    }

    public static void openLauncher(Activity from, String distribution) { openLauncher(from, distribution, false); }

    /** Shows the launcher; with start, it starts the distribution at once. */
    public static void openLauncher(Activity from, String distribution, boolean start) {
        Intent intent = new Intent(from, LauncherActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        if (distribution != null) intent.putExtra("launcher.last", distribution);
        if (start && distribution != null) intent.putExtra(EXTRA_AUTOSTART, distribution);
        from.startActivity(intent);
    }

    public String chosenLanguage() { return prefs(context).getString("language", null); }

    public String renderer() {
        String chosen = prefs(context).getString("renderer." + id, null);
        return chosen != null ? chosen : Spec.get(context).root.optJSONObject("renderers") != null
            ? Spec.get(context).root.optJSONObject("renderers").optString("default", "gles") : "gles";
    }

    public File folder(String part) { return folder(context, id, part); }

    public String option(String key) { return prefs(context).getString("option." + key, null); }

    /** "Skip the opening videos": on unless the player turned it off. */
    public boolean skipIntro() { return !"0".equals(prefs(context).getString("intro." + id, "1")); }

    /** Texture conversion is offered when the port declares a backend. */
    public boolean mightNeedTextureConversion() { return Spec.get(context).root.optJSONObject("textures") != null; }

    /** The start is about to load the engine; a start that never reaches {@link #firstFrame} is remembered. */
    public void starting() {
        prefs(context).edit().putLong("starting." + id, System.currentTimeMillis()).remove("failure." + id).apply();
    }

    public void firstFrame(View game) {
        prefs(context).edit().remove("starting." + id).putLong("started." + id, System.currentTimeMillis()).apply();
    }

    public void failed(String reason) {
        prefs(context).edit().putString("failure." + id, reason != null ? reason : "").remove("starting." + id).apply();
    }

    /** The game closed (code 0) or asks for another distribution (next). */
    public void exiting(int code, String next) {
        prefs(context).edit().remove("starting." + id).putInt("exit." + id, code).apply();
        if (context instanceof Activity) openLauncher((Activity) context, next != null ? next : id, next != null);
    }

    /** The reason the last start of the distribution failed, or null. */
    static String lastFailure(Context context, String distribution) {
        String failure = prefs(context).getString("failure." + distribution, null);
        return failure != null && !failure.isEmpty() ? failure : null;
    }
}
