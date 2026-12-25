package org.homm5.port;

import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Enumeration;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

/** Any Vulkan driver kept in /sdcard/HeroesV/drivers: a bare .so, or an adrenotools package (a ZIP whose
 *  meta.json names the library in "libraryName"). The start menu lists them, adds one the player picks with
 *  the system file picker, and passes the chosen file's name to prepare(). It is copied into the
 *  app's own folder, where adrenotools can open it, and handed to the renderer as the player's own driver
 *  (PORT_TURNIP_DRIVER / PORT_PANVK_DRIVER), which accepts it whatever GPU family or vendor it is for:
 *  Turnip, PanVK, a Mali or Adreno vendor build, Panfrost, any other Mesa driver. The launcher's own
 *  import button checks that a driver is Turnip or PanVK; this folder is the way around that check. */
final class CustomDriver {
    static final String FOLDER = "drivers", COPY = "vulkan-drivers-custom";
    private static final Pattern LIBRARY = Pattern.compile("\"libraryName\"\\s*:\\s*\"([^\"]+)\"");

    private CustomDriver() { }

    /** The driver files in the folder, newest first. */
    static String[] list(File base) {
        File[] files = new File(base, FOLDER).listFiles();
        if (files == null) return new String[0];
        java.util.List<File> found = new java.util.ArrayList<>();
        for (File file : files) {
            String name = file.getName().toLowerCase(java.util.Locale.ROOT);
            if (file.isFile() && (name.endsWith(".so") || name.endsWith(".zip"))) found.add(file);
        }
        java.util.Collections.sort(found, (x, y) -> Long.compare(y.lastModified(), x.lastModified()));
        String[] names = new String[found.size()];
        for (int i = 0; i < names.length; i++) names[i] = found.get(i).getName();
        return names;
    }

    /** Copies a file the player picked into the folder; returns its name. */
    static String importFrom(Context context, Uri uri, File base) throws IOException {
        String name = null;
        try (Cursor cursor = context.getContentResolver().query(uri, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) name = cursor.getString(0);
        } catch (RuntimeException e) { name = null; }
        if (name == null) name = safe(String.valueOf(uri.getLastPathSegment()));
        name = safe(name);
        String lower = name.toLowerCase(java.util.Locale.ROOT);
        if (!lower.endsWith(".so") && !lower.endsWith(".zip")) throw new IOException("elige un .so o un ZIP de adrenotools");
        File dir = new File(base, FOLDER);
        if (!dir.mkdirs() && !dir.isDirectory()) throw new IOException("no se puede crear " + dir);
        InputStream in = context.getContentResolver().openInputStream(uri);
        if (in == null) throw new IOException("no se puede leer el archivo");
        copy(in, new File(dir, name));
        return name;
    }

    /** The named driver copied where adrenotools can open it: its absolute path, or null when the name is
     *  empty (the launcher's driver), the file is gone or it cannot be copied. */
    static String prepare(Context context, File base, String name) {
        if (name == null || name.isEmpty()) return null;
        File chosen = new File(new File(base, FOLDER), safe(name));
        if (!chosen.isFile()) return null;
        File dir = new File(context.getFilesDir(), COPY);
        try {
            clear(dir);
            if (!dir.mkdirs() && !dir.isDirectory()) throw new IOException("cannot create " + dir);
            File out = chosen.getName().toLowerCase(java.util.Locale.ROOT).endsWith(".zip") ? fromPackage(chosen, dir)
                : copy(new FileInputStream(chosen), new File(dir, safe(chosen.getName())));
            out.setReadable(true, false);
            out.setExecutable(true, false);
            android.util.Log.i("HeroesV", "custom Vulkan driver " + chosen.getName() + " -> " + out);
            return out.getAbsolutePath();
        } catch (IOException | RuntimeException e) {
            android.util.Log.w("HeroesV", "custom Vulkan driver " + chosen.getName() + " not usable: " + e);
            return null;
        }
    }

    private static File fromPackage(File zip, File dir) throws IOException {
        try (ZipFile archive = new ZipFile(zip)) {
            ZipEntry meta = archive.getEntry("meta.json");
            String library = null;
            if (meta != null) {
                try (InputStream in = archive.getInputStream(meta)) {
                    Matcher m = LIBRARY.matcher(new String(readAll(in), StandardCharsets.UTF_8));
                    if (m.find()) library = m.group(1);
                }
            }
            if (library == null) {   // no meta.json: the one .so in the archive
                for (Enumeration<? extends ZipEntry> e = archive.entries(); e.hasMoreElements();) {
                    ZipEntry entry = e.nextElement();
                    if (!entry.isDirectory() && entry.getName().endsWith(".so")) { library = entry.getName(); break; }
                }
            }
            if (library == null) throw new IOException("no driver library in the package");
            ZipEntry entry = archive.getEntry(library);
            if (entry == null) throw new IOException(library + " is not in the package");
            return copy(archive.getInputStream(entry), new File(dir, safe(library)));
        }
    }

    private static File copy(InputStream in, File target) throws IOException {
        try (InputStream source = in; OutputStream out = new FileOutputStream(target)) {
            byte[] buffer = new byte[1 << 16];
            for (int n; (n = source.read(buffer)) > 0;) out.write(buffer, 0, n);
        }
        return target;
    }

    private static byte[] readAll(InputStream in) throws IOException {
        java.io.ByteArrayOutputStream out = new java.io.ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        for (int n; (n = in.read(buffer)) > 0;) out.write(buffer, 0, n);
        return out.toByteArray();
    }

    /** A file name without folders: a package entry must not write outside the copy folder. */
    private static String safe(String name) {
        String leaf = name.substring(Math.max(name.lastIndexOf('/'), name.lastIndexOf('\\')) + 1);
        return leaf.isEmpty() ? "driver.so" : leaf;
    }

    private static void clear(File dir) {
        File[] old = dir.listFiles();
        if (old != null) for (File file : old) file.delete();
    }
}
