package io.github.owallzz.moonsprout;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Intent;
import android.os.Bundle;
import android.os.Process;
import android.os.SystemClock;

import java.util.List;

/**
 * Restarts the game in a new process (the usual "process phoenix" pattern). Runs in the
 * ":restart" process: it makes sure the old game process is gone, starts MoonsproutActivity in a
 * fresh task (which reads its arguments from the handoff file the old process wrote), and ends
 * its own process.
 */
public final class RestartActivity extends Activity {
    static final String EXTRA_PID = "io.github.owallzz.moonsprout.OLD_PID";
    // How long to wait for the old process to be gone before starting the new one anyway.
    private static final long EXIT_WAIT_MS = 2000;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        int oldPid = getIntent().getIntExtra(EXTRA_PID, -1);
        if (oldPid > 0 && oldPid != Process.myPid() && isOurGameProcess(oldPid)) {
            Process.killProcess(oldPid); // normally exiting already: the game quits right after asking
            // The new activity must not be handed to the dying process: wait until the system itself
            // no longer lists it.
            final long deadline = SystemClock.uptimeMillis() + EXIT_WAIT_MS;
            while (isOurGameProcess(oldPid) && SystemClock.uptimeMillis() < deadline) {
                SystemClock.sleep(20);
            }
        }
        Intent relaunch = new Intent(this, MoonsproutActivity.class);
        relaunch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
        startActivity(relaunch);
        finish();
        Runtime.getRuntime().exit(0);
    }

    // Only the app's own main process, never a pid the system has since given to something else.
    private boolean isOurGameProcess(int pid) {
        ActivityManager am = getSystemService(ActivityManager.class);
        List<ActivityManager.RunningAppProcessInfo> processes = am != null ? am.getRunningAppProcesses() : null;
        if (processes == null) {
            return false;
        }
        for (ActivityManager.RunningAppProcessInfo info : processes) {
            if (info.pid == pid) {
                return getPackageName().equals(info.processName);
            }
        }
        return false;
    }
}
