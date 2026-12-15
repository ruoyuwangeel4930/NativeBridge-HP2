package dev.nativebridge.racer;

import android.app.AlertDialog;
import android.content.Intent;
import android.content.ClipData;
import android.view.KeyEvent;
import android.view.Gravity;
import android.widget.TextView;
import android.content.ClipboardManager;
import android.content.SharedPreferences;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Typeface;
import android.os.Bundle;
import android.view.Choreographer;
import android.view.DisplayCutout;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.RelativeLayout;
import android.widget.Toast;

import java.io.FileDescriptor;
import java.io.PrintWriter;
import org.libsdl.app.SDLActivity;
import static dev.nativebridge.racer.Pad.*;

/** Only the button rectangles are views above SDLSurface. Menu taps in all
 * other areas and physical gamepads follow SDL's normal event path. */
public final class MainActivity extends SDLActivity {
    private static native void controls(int buttonMask, int steer, int aspect);
    private static native long uiState();
    private static native int frameRate(boolean enabled);
    private static native int[] frameHistory();
    private static native long[] frameStatus();
    private static native void frameTick(long timeNanos);
    private final Choreographer.FrameCallback vsync = new Choreographer.FrameCallback() {
        @Override public void doFrame(long timeNanos) {
            if (!resumed || failed || isFinishing() || isDestroyed()) {
                frameTick(0);
                return;
            }
            frameTick(timeNanos);
            updateInput(uiState());
            if (showFps) sampleFps();
            Choreographer.getInstance().postFrameCallback(this);
        }
    };
    @Override protected String[] getLibraries() {
        return new String[]{"SDL3", "c++_shared", "dxvk_d3d9", "dxvk_d3d8", "main"};
    }
    private final Pad pad = new Pad();
    private final Key[] keys = new Key[TOGGLE+1];
    private SharedPreferences prefs;
    private boolean visible;
    private int resolution, pending, context;
    private boolean attached;
    private View pointer;
    private TextView apply;
    private boolean showFps, resumed;
    private int fps = -1, peakMs;
    private void sampleFps() {
        int reading = frameRate(true);
        int current = (short)reading, peak = reading >>> 16;
        if (current != fps || peak != peakMs) {
            fps = current;
            peakMs = peak;
            keys[FPS].invalidate();
        }
    }

    private void updateMeter() {
        if (prefs == null) return;
        fps = -1;
        peakMs = 0;
        if (showFps && resumed && !failed) sampleFps();
        else frameRate(false);
        keys[FPS].invalidate();
    }

    @Override protected void onResume() {
        super.onResume();
        resumed=true;
        if (prefs != null) Choreographer.getInstance().postFrameCallback(vsync);
        updateMeter();
    }

    @Override public void dump(String prefix, FileDescriptor fd, PrintWriter out, String[] args) {
        if (prefs != null && args != null && args.length>0 && "nb-ui".equals(args[0])) {
            int z=(int)uiState()>>>3;
            out.println("NB_UI connected="+attached+" phase="+context+" touch="+keys[GAS].isShown()
                +" corner="+keys[TOGGLE].isShown()+" fps="+showFps+" mode="+resolution+" pending="+pending
                +" cursor="+pointer.isShown()+" lastZones(R,L,RT,LT)="
                +(z&127)+","+((z>>>7)&127)+","+((z>>>14)&127)+","+((z>>>21)&127));
            return;
        }
        if (prefs != null && args != null && args.length>0 && "nb-status".equals(args[0])) {
            out.println("NB_STATUS " + java.util.Arrays.toString(frameStatus()));
            return;
        }
        String query = args != null && args.length > 0 ? args[0] : null;
        boolean render = "nb-frames-render".equals(query);
        boolean detailed = render || "nb-frames-detail".equals(query);
        if (prefs == null || (!detailed && !"nb-frames".equals(query))) {
            super.dump(prefix,fd,out,args);
            return;
        }
        int[] samples = frameHistory();
        out.println("NB_FRAME id,elapsed_us,present_us,reacquire_us,waits_us,cpu_us,draws,first_draw_us,io_us,io_calls,pace_us,worker_io_us,worker_io_calls,end_ms"
                + (detailed ? ",phase,yield_us,yields,max_yield_us,voluntary_cs,involuntary_cs,first_draw_cpu_us,pre_present_us,pre_present_cpu_us" : "")
                + (render ? ",vb_locks,vb_discards,vb_fallbacks,vb_lock_us,vb_max_lock_us,vb_bytes,first_draw_core,pre_present_core" : ""));
        if (samples == null) return;
        StringBuilder line = new StringBuilder(160);
        final int stride = 31;
        final int fields = render ? stride : detailed ? 23 : 14;
        for (int i=0; i+stride<=samples.length; i+=stride) {
            line.setLength(0);
            line.append("NB_FRAME ").append(samples[i]);
            for (int j=1;j<fields;++j) line.append(',').append(samples[i+j]);
            out.println(line);
        }
    }
    private boolean failed;
    private AlertDialog aspectDialog;
    private LaunchPanel launch;

    private void dismissLaunch() {
        if (launch == null) return;
        if (launch.getParent() instanceof android.view.ViewGroup)
            ((android.view.ViewGroup)launch.getParent()).removeView(launch);
        launch = null;
    }
    private static void closeGame() {
        android.os.Process.killProcess(android.os.Process.myPid());
    }
    /** Called once after the first successful Present, on the game thread. */
    public void gameReady() {
        // This JNI callback runs on the thread doing the guest rendering.
        try {
            android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_DISPLAY);
        } catch (SecurityException ignored) {
            // Continue at normal priority on devices that restrict promotion.
        }
        runOnUiThread(this::dismissLaunch);
    }

    public void gameFinished() {
        runOnUiThread(() -> {
            if (isFinishing() || isDestroyed()) return;
            resumed=false;
            updateMeter();
            finishAndRemoveTask();
        });
    }

    /** Called by the native host on a terminal error. Some failed game threads
     * cannot finish an SDL shutdown, so the dialog offers a process exit. */
    public void reportError(String reason) {
        runOnUiThread(() -> {
            if (failed || isFinishing() || isDestroyed()) return;
            failed = true;
            updateMeter();
            if (aspectDialog != null) aspectDialog.dismiss();
            cancelTouches();
            dismissLaunch();
            String detail = reason == null || reason.trim().isEmpty()
                    ? "No error details are available." : reason;
            AlertDialog dialog = new AlertDialog.Builder(this)
                    .setTitle("Game stopped")
                    .setMessage(detail)
                    .setCancelable(false)
                    .setPositiveButton("Quit Game", (d, which) -> closeGame())
                    .setNeutralButton("Copy Details", null)
                    .show();
            dialog.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(v -> {
                ClipboardManager clipboard = getSystemService(ClipboardManager.class);
                if (clipboard != null) {
                    clipboard.setPrimaryClip(ClipData.newPlainText("Error details",detail));
                    Toast.makeText(this,"Copied",Toast.LENGTH_SHORT).show();
                }
            });
        });
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (mBrokenLibraries || mLayout == null) return;
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        WindowManager.LayoutParams window = getWindow().getAttributes();
        window.preferredRefreshRate = 60f;
        getWindow().setAttributes(window);
        prefs = getSharedPreferences("driving", MODE_PRIVATE);
        resolution = prefs.getInt("resolution", prefs.getInt("aspect", 2));
        showFps = prefs.getBoolean("fps",false);
        visible = prefs.getBoolean("controls", true);
        mLayout.setMotionEventSplittingEnabled(true);
        for (int k : KEYS) {
            Key key = keys[k] = new Key(k);
            mLayout.addView(key, new RelativeLayout.LayoutParams(1, 1));
        }
        mLayout.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> place());
        mLayout.setOnApplyWindowInsetsListener((v,insets) -> {
            // Never consume the insets needed by SDLSurface.
            v.post(this::place);
            return insets;
        });
        createOverlay();
        refresh();
        controls(0,0,resolution);
        launch = new LaunchPanel(this, this::dismissLaunch, MainActivity::closeGame);
        int fill = RelativeLayout.LayoutParams.MATCH_PARENT;
        mLayout.addView(launch, new RelativeLayout.LayoutParams(fill,fill));
    }

    private void place() {
        if (mLayout == null || mLayout.getContext() != this || mLayout.getWidth() == 0) return;
        int left=0, right=0, top=0, bottom=0;
        WindowInsets wi = mLayout.getRootWindowInsets();
        DisplayCutout cut = wi == null ? null : wi.getDisplayCutout();
        if (cut != null) {
            left = cut.getSafeInsetLeft(); right = cut.getSafeInsetRight();
            top = cut.getSafeInsetTop(); bottom = cut.getSafeInsetBottom();
        }
        int width=mLayout.getWidth()-left-right, height=mLayout.getHeight()-top-bottom;
        if (width <= 0 || height <= 0) return;
        pad.layout(left, top, width, height, getResources().getDisplayMetrics().density);
        for (int k : KEYS) {
            Box box = pad.boxes[k];
            RelativeLayout.LayoutParams lp = (RelativeLayout.LayoutParams)keys[k].getLayoutParams();
            if (lp.width == box.w && lp.height == box.h && lp.leftMargin == box.x && lp.topMargin == box.y)
                continue;
            lp.width=box.w; lp.height=box.h;
            lp.leftMargin=box.x; lp.topMargin=box.y;
            keys[k].setLayoutParams(lp);
        }
    }

    private void refresh() {
        for (int k : KEYS) {
            Key key = keys[k];
            // The counter doubles as a transparent on/off target with a pad.
            boolean driving=context==1;
            boolean shown=k==FPS || (!attached && (k==TOGGLE ||
                (visible && (driving || k==BACK || (context==0 && k==START)))));
            key.setVisibility(shown ? View.VISIBLE : View.GONE);
            key.setSelected(k==FPS && showFps);
            key.setContentDescription(label(k));
            key.invalidate();
        }
    }
    private void setOption(int k) {
        if (k == TOGGLE) {
            if (attached) return;
            visible = !visible;
            cancelTouches();
            prefs.edit().putBoolean("controls",visible).apply();
            place();
            refresh();
            return;
        }
        if (k == FPS) {
            showFps = !showFps;
            prefs.edit().putBoolean("fps",showFps).apply();
            updateMeter();
            refresh();
            return;
        }
    }
    private void createOverlay() {
        pointer = new View(this) {
            private final Paint pen = new Paint(Paint.ANTI_ALIAS_FLAG);
            private final Path shape = new Path();
            @Override protected void onDraw(Canvas c) {
                float u=getWidth()/22f;
                shape.rewind();
                shape.moveTo(2*u,2*u); shape.lineTo(17*u,13*u);
                shape.lineTo(10*u,14*u); shape.lineTo(6*u,20*u); shape.close();
                pen.setStyle(Paint.Style.STROKE);
                pen.setStrokeWidth(2*u); pen.setStrokeJoin(Paint.Join.ROUND);
                pen.setColor(0xff071521); c.drawPath(shape,pen);
                pen.setStyle(Paint.Style.FILL); pen.setColor(0xffe1f6ff); c.drawPath(shape,pen);
            }
        };
        pointer.setVisibility(View.GONE);
        float density=getResources().getDisplayMetrics().density;
        int size=Math.round(22*density);
        mLayout.addView(pointer,new RelativeLayout.LayoutParams(size,size));
        apply=new TextView(this);
        apply.setTextSize(13); apply.setTypeface(Typeface.DEFAULT_BOLD);
        apply.setTextColor(0xffe4f6ff); apply.setBackgroundColor(0xea102334);
        apply.setGravity(Gravity.CENTER);
        int inset=Math.round(12*density);
        apply.setPadding(inset,inset,inset,inset);
        apply.setVisibility(View.GONE);
        apply.setOnClickListener(v -> confirmMode());
        RelativeLayout.LayoutParams lp=new RelativeLayout.LayoutParams(-2,-2);
        lp.addRule(RelativeLayout.CENTER_HORIZONTAL);
        lp.topMargin=Math.round(4*density);
        mLayout.addView(apply,lp);
    }
    private void updateInput(long state) {
        boolean connected=(state&1)!=0;
        int nextContext=(int)(state>>>1)&3;
        if (connected!=attached || nextContext!=context) {
            context=nextContext;
            attached=connected;
            apply.setVisibility(!attached && pending!=0 ? View.VISIBLE : View.GONE);
            cancelTouches();
            refresh();
        }
        int pos=(int)(state>>>32);
        if (pos!=0) {
            pos--;
            pointer.setX((pos>>>16)-pointer.getWidth()/11f);
            pointer.setY((pos&65535)-pointer.getHeight()/11f);
            pointer.setVisibility(View.VISIBLE);
        } else if (pointer.getVisibility()==View.VISIBLE) pointer.setVisibility(View.GONE);
    }

    private String modeName(int size) {
        int w=size>>>16,h=size&65535;
        String ratio=3*w==4*h ? "4:3" : 9*w==16*h ? "16:9" : 9*w==20*h ? "20:9" : "Native";
        return w+" × "+h+"  ·  "+ratio;
    }
    public void resolutionChanged(String value) {
        runOnUiThread(() -> {
            pending=Integer.parseInt(value);
            if (pending!=0) apply.setText(modeName(pending)+"     Apply  [START]");
            apply.setVisibility(attached || pending==0 ? View.GONE : View.VISIBLE);
        });
    }
    public void graphicsClosed() {
        runOnUiThread(this::confirmMode);
    }
    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (pending!=0 && event.getKeyCode()==KeyEvent.KEYCODE_BUTTON_START) {
            if (event.getAction()==KeyEvent.ACTION_UP) confirmMode();
            return true;
        }
        return super.dispatchKeyEvent(event);
    }
    private void confirmMode() {
        if (pending==0 || failed || aspectDialog!=null || isFinishing() || isDestroyed()) return;
        final int next=pending;
        aspectDialog=new AlertDialog.Builder(this)
                .setTitle("Apply "+modeName(next)+"?")
                .setMessage("The game will restart to update the camera and menus. Unsaved race progress will be lost.")
                .setNegativeButton("Cancel",null)
                .setPositiveButton("Apply & Restart",(dialog, which) -> {
                    if (failed || isFinishing() || isDestroyed()) return;
                    if (!prefs.edit().putInt("resolution",next).commit()) {
                        prefs.edit().putInt("resolution",resolution).apply();
                        Toast.makeText(this,"Could not save resolution.",Toast.LENGTH_SHORT).show();
                        return;
                    }
                    startActivity(new Intent(this,RestartActivity.class)
                        .putExtra("oldPid",android.os.Process.myPid()));
                    finish();
                }).create();
        aspectDialog.setOnDismissListener(dialog -> {
            pending=0; apply.setVisibility(View.GONE); aspectDialog=null;
        });
        aspectDialog.setOnKeyListener((dialog,key,event) -> {
            if (key!=KeyEvent.KEYCODE_BUTTON_A && key!=KeyEvent.KEYCODE_BUTTON_B) return false;
            if (event.getAction()==KeyEvent.ACTION_UP) {
                if (key==KeyEvent.KEYCODE_BUTTON_B) dialog.cancel();
                else aspectDialog.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            }
            return true;
        });
        aspectDialog.show();
    }
    private void cancelTouches() {
        if (prefs == null || mBrokenLibraries) return;
        pad.clear();
        if (!failed) controls(0,0,resolution);
        for (int k : KEYS) if (k < FPS) keys[k].setPressed(false);
    }
    @Override protected void onPause() {
        resumed=false;
        if (prefs != null) {
            Choreographer.getInstance().removeFrameCallback(vsync);
            frameTick(0);
        }
        updateMeter();
        cancelTouches();
        super.onPause();
    }
    @Override public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (!hasFocus) cancelTouches();
    }

    private void handle(int key, View source, MotionEvent event) {
        int action=event.getActionMasked(), i=event.getActionIndex();
        if (action == MotionEvent.ACTION_CANCEL) { cancelTouches(); return; }
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN)
            pad.down(event.getPointerId(i), key);
        if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP)
            pad.up(event.getPointerId(i));
        if (action == MotionEvent.ACTION_MOVE) {
            for (int j=0; j<event.getPointerCount(); ++j) {
                float x=source.getLeft()+event.getX(j), y=source.getTop()+event.getY(j);
                int target=pad.bindingAt(x,y);
                pad.move(event.getPointerId(j),target>=0 && keys[target].isShown() ? target : NONE);
            }
        }
        if (pad.update()) {
            for (int k : KEYS) if (k < FPS) keys[k].setPressed((pad.held & 1<<k) != 0);
            int mask=pad.mask();
            if (context==1 && (mask & (1<<BACK))!=0)
                mask=(mask & ~(1<<BACK)) | 4; // handbrake during a race
            controls(mask,pad.steer(),resolution);
        }
    }

    private String label(int key) {
        switch (key) {
            case LEFT: return "Left";
            case RIGHT: return "Right";
            case GAS: return "GAS";
            case BRAKE: return "BRAKE";
            case SHIFT_DOWN: return "SHIFT −";
            case SHIFT_UP: return "SHIFT +";
            case BACK: return context==1 ? "E-BRAKE" : context==2 ? "CANCEL" : "BACK";
            case START: return context==1 ? "PAUSE" : "OK";
            case FPS: return showFps ? "Hide FPS" : "FPS";
            default: return visible ? "Hide controls" : "Show controls";
        }
    }

    private final class Key extends View {
        final int code;
        final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        final Path arrow = new Path();
        Key(int key) {
            super(MainActivity.this);
            code = key;
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTypeface(Typeface.DEFAULT_BOLD);
            if (key >= FPS) setOnClickListener(v -> setOption(code));
            setFocusable(false);
            setSoundEffectsEnabled(false);
        }
        @Override public boolean onTouchEvent(MotionEvent e) {
            if (code >= FPS) return super.onTouchEvent(e);
            handle(code,this,e);
            return true;
        }
        @Override protected void drawableStateChanged() {
            super.drawableStateChanged();
            invalidate();
        }
        private void line(Canvas c, String s, float size, float y) {
            paint.setTextSize(size);
            c.drawText(s, getWidth()/2f, y - (paint.ascent()+paint.descent())*.5f, paint);
        }
        @Override protected void onDraw(Canvas c) {
            float w=getWidth(), h=getHeight();
            float unit = h / (code == GAS ? 84 : code == BRAKE ? 76 :
                    code == LEFT || code == RIGHT ? 74 : code == SHIFT_DOWN || code == SHIFT_UP ? 50 :
                    code == START || code == BACK ? 46 : 44);
            if (code==TOGGLE) return;
            if (code==FPS) {
                if (!showFps) return;
                paint.setStyle(Paint.Style.FILL);
                paint.setColor(0xffffe234);
                paint.setShadowLayer(unit*2,0,unit,0xff060808);
                line(c,(fps<0 ? "–" : Integer.toString(fps))+" FPS",10*unit,12*unit);
                if (peakMs>0) line(c,peakMs+" ms",9*unit,23*unit);
                paint.clearShadowLayer();
                return;
            }
            boolean active = isPressed() || isSelected();
            int accent = code == BRAKE ? 0xffff977c : code == GAS ? 0xff7df8c4 : 0xffe4f6ff;
            float inset=unit*2, vertical=code>=FPS || code==START || code==BACK ? unit*6 : inset;
            float radius = (code == GAS || code == BRAKE) ? w/2 : 12*unit;
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(active ? accent : 0xa008111c);
            c.drawRoundRect(inset,vertical,w-inset,h-vertical,radius,radius,paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(unit*(code < FPS ? 1.6f : 1));
            paint.setColor(accent);
            paint.setAlpha(active ? 255 : code>=FPS ? 88 : 190);
            c.drawRoundRect(inset,vertical,w-inset,h-vertical,radius,radius,paint);
            paint.setColor(active ? 0xff08111c : accent);
            if (code == LEFT || code == RIGHT) {
                float dx=unit*(code == LEFT ? -1 : 1);
                arrow.rewind();
                arrow.moveTo(w/2-5*dx,h/2-12*unit);
                arrow.lineTo(w/2+6*dx,h/2);
                arrow.lineTo(w/2-5*dx,h/2+12*unit);
                paint.setStrokeCap(Paint.Cap.ROUND);
                paint.setStrokeJoin(Paint.Join.ROUND);
                paint.setStrokeWidth(unit*4);
                c.drawPath(arrow,paint);
            } else {
                paint.setStyle(Paint.Style.FILL);
                line(c,label(code),unit*(code==GAS ? 18 : code==BRAKE ? 15 : code==SHIFT_DOWN || code==SHIFT_UP ? 14 : code==BACK ? 11 : 12),h/2);
            }
        }
    }
}
