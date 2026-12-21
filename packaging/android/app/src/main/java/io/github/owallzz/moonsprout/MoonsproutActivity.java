package io.github.owallzz.moonsprout;

import android.content.Intent;
import android.os.Process;
import android.util.Log;

import dev.encounter.borealis.BorealisActivity;

/**
 * Moonsprout's Android entry point. BorealisActivity (extern/borealis) brings SDL's activity,
 * immersive mode, the surface lifecycle handling Aurora needs, and the folder and file dialogs.
 * The game itself is libmain.so (SDL_main, port/main.cpp).
 */
public final class MoonsproutActivity extends BorealisActivity {
    private static final String TAG = "Moonsprout";

    /**
     * Called from native code (port/launcher/restart.cpp) when a setting needs a fresh process.
     * RestartActivity runs in a process of its own and starts the game again with these
     * arguments once this process has exited. Returns false if it could not be started.
     */
    public boolean restartWithArguments(String[] args) {
        Intent relaunch = new Intent(this, MoonsproutActivity.class);
        relaunch.putExtra("borealis_argv", args);
        Intent restart = new Intent(this, RestartActivity.class);
        restart.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        restart.putExtra(RestartActivity.EXTRA_RELAUNCH, relaunch);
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
