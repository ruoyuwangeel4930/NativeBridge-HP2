package dev.nativebridge.racer;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Intent;
import android.os.Bundle;
import android.os.SystemClock;
import android.view.Gravity;
import android.widget.TextView;

/** Wait outside SDL while it releases the surface and native game globals. */
public final class RestartActivity extends Activity {
    private long deadline;
    private TextView label;

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        label=new TextView(this);
        label.setGravity(Gravity.CENTER);
        label.setText("Applying resolution…");
        setContentView(label);
        deadline=SystemClock.uptimeMillis()+6000;
    }
    @Override protected void onResume() {
        super.onResume();
        label.postDelayed(relaunch,350);
    }
    @Override protected void onPause() {
        label.removeCallbacks(relaunch);
        super.onPause();
    }
    private final Runnable relaunch = new Runnable() {
        @Override public void run() {
            int pid=getIntent().getIntExtra("oldPid",-1);
            ActivityManager manager=getSystemService(ActivityManager.class);
            java.util.List<ActivityManager.RunningAppProcessInfo> running=manager.getRunningAppProcesses();
            if (running!=null) for (ActivityManager.RunningAppProcessInfo app : running) {
                if (app.pid!=pid || !getPackageName().equals(app.processName)) continue;
                if (SystemClock.uptimeMillis()<deadline) label.postDelayed(this,100);
                else { label.setText("Resolution saved. Reopen the game to continue."); }
                return;
            }
            startActivity(new Intent(RestartActivity.this,MainActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK|Intent.FLAG_ACTIVITY_CLEAR_TASK));
            finish();
        }
    };
}
