package io.github.owallzz.moonsprout;

import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.os.Process;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;

import dev.encounter.borealis.BorealisActivity;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * Moonsprout's Android entry point. BorealisActivity (extern/borealis) brings SDL's activity,
 * immersive mode, the surface lifecycle handling Aurora needs, and the folder and file dialogs.
 * The game itself is libmain.so (SDL_main, port/main.cpp).
 */
public final class MoonsproutActivity extends BorealisActivity {
    private static final String TAG = "Moonsprout";
    // Written by port/launcher/restart.cpp into the cache directory just before it asks for a restart
    // (format there). Not the files directory: BorealisDocumentsProvider lets the user edit that one.
    private static final String HANDOFF_FILE = "restart-handoff";
    private static final String HANDOFF_HEADER = "mppm-restart 1\n";
    // A handoff older than this was never picked up (the restart failed): an ordinary start ignores it.
    private static final long HANDOFF_MAX_AGE_MS = 60_000;
    // The save folder RecompSaveDoor opens (AndroidManifest.xml).
    private static final String SAVES_DIR = "USA";

    // The save files when the game left the screen, or null while it is on it.
    private Map<String, String> savesWhenStopped;

    @Override
    protected void onStop() {
        super.onStop();
        savesWhenStopped = saveFiles();
    }

    /**
     * RecompLauncher can put another save in place (a newer one from the player's PC, a backup)
     * while the game waits in the background. The game would carry on with the old one in memory and
     * write it over the new one at the next save, so it starts again instead.
     */
    @Override
    protected void onStart() {
        super.onStart();
        Map<String, String> before = savesWhenStopped;
        savesWhenStopped = null;
        if (before != null && !before.equals(saveFiles())) {
            Log.i(TAG, "The saves changed while the game was in the background: starting again");
            restart();
        }
    }

    /** Every save file by path, with its size and time. */
    private Map<String, String> saveFiles() {
        Map<String, String> files = new HashMap<>();
        listFiles(new File(getFilesDir(), SAVES_DIR), files);
        return files;
    }

    private static void listFiles(File dir, Map<String, String> out) {
        File[] children = dir.listFiles();
        if (children == null) {
            return;
        }
        for (File child : children) {
            if (child.isDirectory()) {
                listFiles(child, out);
            } else {
                out.put(child.getPath(), child.length() + " " + child.lastModified());
            }
        }
    }

    /**
     * The game's command line. This activity is exported (it is the launcher entry), so the
     * borealis_args / borealis_argv intent extras would let any app pass arguments: they are read
     * only in debuggable builds, for development (docs/ANDROID.md). A restart's arguments come
     * from the private handoff file instead, which also restores the MPPM_* environment.
     */
    @Override
    protected String[] getArguments() {
        String[] handoff = readHandoff();
        if (handoff != null) {
            return handoff;
        }
        if ((getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) != 0) {
            return super.getArguments();
        }
        return new String[0];
    }

    private String[] readHandoff() {
        File file = new File(getCacheDir(), HANDOFF_FILE);
        if (!file.isFile()) {
            return null;
        }
        byte[] data;
        try (InputStream in = new FileInputStream(file)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            int n;
            while ((n = in.read(buffer)) > 0) {
                out.write(buffer, 0, n);
            }
            data = out.toByteArray();
        } catch (IOException e) {
            Log.w(TAG, "Unable to read the restart handoff", e);
            data = null;
        }
        final long age = System.currentTimeMillis() - file.lastModified();
        if (!file.delete()) { // one shot, whatever it held
            Log.w(TAG, "Unable to delete the restart handoff");
        }
        if (data == null || age < 0 || age > HANDOFF_MAX_AGE_MS) {
            return null;
        }
        byte[] header = HANDOFF_HEADER.getBytes(StandardCharsets.US_ASCII);
        if (data.length < header.length) {
            return null;
        }
        for (int i = 0; i < header.length; i++) {
            if (data[i] != header[i]) {
                return null;
            }
        }
        List<String> args = new ArrayList<>();
        int start = header.length;
        for (int i = start; i < data.length; i++) {
            if (data[i] != 0) {
                continue;
            }
            if (i > start) {
                String record = new String(data, start + 1, i - start - 1, StandardCharsets.UTF_8);
                if (data[start] == 'A') {
                    args.add(record);
                } else if (data[start] == 'E') {
                    int eq = record.indexOf('=');
                    if (eq > 0 && record.startsWith("MPPM_")) {
                        try {
                            Os.setenv(record.substring(0, eq), record.substring(eq + 1), true);
                        } catch (ErrnoException e) {
                            Log.w(TAG, "Unable to restore " + record.substring(0, eq), e);
                        }
                    }
                }
            }
            start = i + 1;
        }
        return args.toArray(new String[0]);
    }

    /**
     * Called from native code (port/launcher/restart.cpp) when a setting needs a fresh process,
     * after it has written the handoff. RestartActivity runs in a process of its own and starts
     * the game again once this process is gone. Returns false if it could not be started.
     */
    public boolean restart() {
        Intent restart = new Intent(this, RestartActivity.class);
        restart.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        restart.putExtra(RestartActivity.EXTRA_PID, Process.myPid());
        try {
            startActivity(restart);
            return true;
        } catch (RuntimeException e) {
            Log.e(TAG, "Unable to restart", e);
            return false;
        }
    }
}
