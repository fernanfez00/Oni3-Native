package org.homm5.port.launcher;

import android.content.Context;
import android.content.Intent;
import java.io.File;
import java.io.IOException;
import java.util.Collections;
import java.util.List;
import java.util.Set;

/** What a port supplies to the launcher base (port.json "app.hooks"). Every method has a neutral default. */
public interface PortHooks {
    /** Throws when the game folder is not the supported original. */
    default void verifyInstallation(Context context, String distribution, String part, File folder) throws IOException { }

    /** Adds extras/flags to the intent that starts the distribution's activity. */
    default void prepare(Context context, String distribution, Intent intent) { }

    /** A message when the installation conflicts with another one, else null. */
    default String installationProblem(Context context, String distribution, String part, File folder) { return null; }

    /** Required files that are missing from the folder (empty: complete). */
    default List<String> missing(Context context, String distribution, String part, File folder) { return Collections.emptyList(); }

    /** The renderer the port forces, or null to let the launcher's choice stand. */
    default String renderer(Context context) { return null; }

    default String rendererProblem(Context context, String mode, String gpu, String driver) { return null; }

    default Set<String> packedLibraries(Context context) { return Collections.emptySet(); }

    default File checkLibraries(Context context, String mode, List<String> libraries) throws IOException { return null; }

    default void checkedLibraries(Context context, String mode, File folder) { }

    default String logFile(Context context, String distribution) { return null; }

    /** Runs once per start of the launcher, before it shows anything. */
    default void migrate(Context context) { }
}
