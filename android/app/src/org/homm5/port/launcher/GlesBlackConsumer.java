package org.homm5.port.launcher;

import android.content.Context;
import java.io.File;

/** Heroes V's edition-local black-frame report. The minimal launcher base has no renderer policy to
 *  apply it to, so the report is only consumed (deleted) here. */
public final class GlesBlackConsumer {
    private GlesBlackConsumer() { }

    public static void consume(Context context, String edition, File marker, PortHooks hooks) {
        if (marker.isFile() && !marker.delete()) android.util.Log.w("HeroesV", "cannot remove " + marker);
    }
}
