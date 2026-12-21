package io.github.owallzz.moonsprout;

import android.app.Activity;
import android.content.Intent;
import android.os.Build;
import android.os.Bundle;
import android.os.Process;

/**
 * Restarts the game in a new process (the usual "process phoenix" pattern). Runs in the
 * ":restart" process: it makes sure the old game process is gone, starts MoonsproutActivity in a
 * fresh task with the arguments it was given, and ends its own process.
 */
public final class RestartActivity extends Activity {
    static final String EXTRA_RELAUNCH = "io.github.owallzz.moonsprout.RELAUNCH";
    static final String EXTRA_PID = "io.github.owallzz.moonsprout.OLD_PID";

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Intent intent = getIntent();
        int oldPid = intent.getIntExtra(EXTRA_PID, -1);
        if (oldPid > 0 && oldPid != Process.myPid()) {
            Process.killProcess(oldPid); // normally gone already: the game exits right after asking
        }
        Intent relaunch;
        if (Build.VERSION.SDK_INT >= 33) {
            relaunch = intent.getParcelableExtra(EXTRA_RELAUNCH, Intent.class);
        } else {
            relaunch = intent.getParcelableExtra(EXTRA_RELAUNCH);
        }
        if (relaunch == null) {
            relaunch = new Intent(this, MoonsproutActivity.class);
        }
        // Only ever our own activity, whatever the extra named.
        relaunch.setClass(this, MoonsproutActivity.class);
        relaunch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
        startActivity(relaunch);
        finish();
        Runtime.getRuntime().exit(0);
    }
}
