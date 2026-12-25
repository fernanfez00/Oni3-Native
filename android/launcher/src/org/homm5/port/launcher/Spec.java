package org.homm5.port.launcher;

import android.content.Context;
import android.os.Environment;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.List;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** assets/launcher/port.json, read once per process. */
final class Spec {
    private static Spec cached;
    final JSONObject root;

    private Spec(JSONObject root) { this.root = root; }

    static synchronized Spec get(Context context) {
        if (cached == null) {
            try (InputStream in = context.getAssets().open("launcher/port.json")) {
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                byte[] buffer = new byte[8192];
                for (int n; (n = in.read(buffer)) > 0; ) out.write(buffer, 0, n);
                cached = new Spec(new JSONObject(out.toString("UTF-8")));
            } catch (java.io.IOException | JSONException e) {
                throw new IllegalStateException("assets/launcher/port.json: " + e, e);
            }
        }
        return cached;
    }

    JSONObject app() { return root.optJSONObject("app") != null ? root.optJSONObject("app") : new JSONObject(); }

    String storage() { return app().optString("storage", "Port"); }

    String label() { return app().optString("label", "Game"); }

    String hooksClass() { return app().optString("hooks", ""); }

    List<String> ids() {
        List<String> ids = new ArrayList<>();
        JSONArray list = root.optJSONArray("distributions");
        for (int i = 0; list != null && i < list.length(); i++) ids.add(list.optJSONObject(i).optString("id"));
        return ids;
    }

    JSONObject distribution(String id) {
        JSONArray list = root.optJSONArray("distributions");
        for (int i = 0; list != null && i < list.length(); i++)
            if (id.equals(list.optJSONObject(i).optString("id"))) return list.optJSONObject(i);
        return null;
    }

    /** The distribution's title in the given language (English as the fallback). */
    String title(String id, String language) {
        JSONObject d = distribution(id);
        JSONObject titles = d != null ? d.optJSONObject("title") : null;
        if (titles == null) return id;
        String text = titles.optString(language, "");
        return text.isEmpty() ? titles.optString("en", id) : text;
    }

    private JSONObject part(String id, String part) {
        JSONObject d = distribution(id);
        JSONArray parts = d != null ? d.optJSONArray("parts") : null;
        for (int i = 0; parts != null && i < parts.length(); i++)
            if (part.equals(parts.optJSONObject(i).optString("id"))) return parts.optJSONObject(i);
        return null;
    }

    /** The part's folder before the player picks one: its "folder" with {storage} expanded. */
    File defaultFolder(String id, String part) {
        JSONObject p = part(id, part);
        String path = p != null ? p.optString("folder", "") : "";
        if (path.isEmpty()) path = "{storage}/" + part;
        path = path.replace("{storage}", storage());
        return path.startsWith("/") ? new File(path) : new File(Environment.getExternalStorageDirectory(), path);
    }

    List<String> required(String id, String part) {
        List<String> files = new ArrayList<>();
        JSONObject p = part(id, part);
        JSONArray list = p != null ? p.optJSONArray("required") : null;
        for (int i = 0; list != null && i < list.length(); i++) files.add(list.optString(i));
        return files;
    }
}
