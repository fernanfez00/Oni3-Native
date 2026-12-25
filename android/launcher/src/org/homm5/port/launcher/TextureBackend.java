package org.homm5.port.launcher;

import android.content.Context;
import java.io.File;
import java.util.List;

/** The texture-conversion service a port offers (port.json "textures.backend"). This base only defines the
 *  contract; its own screen does not drive it yet. */
public interface TextureBackend {
    int ETC2 = 1, ASTC = 2;

    final class Scan {
        public String failure;
        public boolean unreadableArchive;
        public long textures, bytes;
        public long converted;
        public long convertedTextures, convertedBytes, removable;
        public boolean originalsRemoved;
    }

    final class Mod {
        public File archive;
        public String key;
        public long size;
        public boolean offered;

        public Mod(File archive, String key, long size, boolean offered) {
            this.archive = archive;
            this.key = key;
            this.size = size;
            this.offered = offered;
        }
    }

    Scan scan(File game);
    int convert(File game, int format, int threads);
    int undo(File game);
    int removeOriginals(File game);
    List<Mod> pendingMods(Context context, String distribution, File game);
    void markMods(Context context, List<Mod> mods, boolean ignore);
    int convertMods(Context context, List<Mod> mods);
    String currentMod();
    boolean unreadableArchive();
    void cancel();
    /** {done, total, bytesDone, bytesTotal} or null. */
    long[] progress();
    String message();
}
