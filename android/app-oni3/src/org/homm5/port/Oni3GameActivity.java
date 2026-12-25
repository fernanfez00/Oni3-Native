package org.homm5.port;

/** Onimusha 3 runs in the main process with its own library (liboni3.so) and game folder. */
public final class Oni3GameActivity extends GameActivity {
    @Override protected String gameEdition() { return "oni3"; }
}
