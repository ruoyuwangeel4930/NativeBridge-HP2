package dev.nativebridge.racer;

import android.app.Activity;
import android.graphics.Canvas;
import android.graphics.LinearGradient;
import android.graphics.Paint;
import android.graphics.Shader;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.SystemClock;
import android.view.Gravity;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;

/** The elapsed time is real. Only the first Present from the renderer marks
 * a successful launch. The user can uncover the SDL surface while waiting. */
final class LaunchPanel extends LinearLayout {
    private static final int MINT = 0xff78f2c2;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final long startedAt = SystemClock.elapsedRealtime();
    private final TextView elapsed, message;
    private final LinearLayout actions;
    private final Runnable tick = new Runnable() {
        @Override public void run() {
            long seconds = (SystemClock.elapsedRealtime() - startedAt) / 1000;
            elapsed.setText((seconds < 10 ? "Starting" : "Waiting for the first frame") + "   ·   " + seconds + " s");
            if (seconds >= 10 && actions.getVisibility() != VISIBLE) {
                message.setText("You can show the game while it loads.");
                actions.setVisibility(VISIBLE);
            }
            if (seconds >= 45) message.setText("Still loading. If the screen stays blank, close the game and try again.");
            postDelayed(this, 1000);
        }
    };

    LaunchPanel(Activity activity, Runnable uncover, Runnable quit) {
        super(activity);
        setOrientation(VERTICAL);
        setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        setWillNotDraw(false);
        setClickable(true);
        setSoundEffectsEnabled(false);
        TextView title = text("Need For Speed Hot Pursuit 2", 26, 0xfff6fbff, true);
        title.setPadding(0, dp(4), 0, dp(16));
        addView(title);

        LinearLayout line = new LinearLayout(activity);
        line.setGravity(Gravity.CENTER_VERTICAL);
        ProgressBar spinner = new ProgressBar(activity, null, android.R.attr.progressBarStyleSmall);
        spinner.setIndeterminate(true);
        spinner.setIndeterminateTintList(android.content.res.ColorStateList.valueOf(MINT));
        line.addView(spinner, dp(19), dp(19));
        elapsed = text("Starting", 16, 0xfff6fbff, false);
        elapsed.setPadding(dp(10), 0, 0, 0);
        line.addView(elapsed);
        addView(line);

        message = text("The first launch prepares game files on your device.", 14, 0xffadbfcd, false);
        message.setPadding(0, dp(9), 0, dp(14));
        addView(message);
        actions = new LinearLayout(activity);
        actions.setVisibility(INVISIBLE);
        actions.addView(action("Show Game", uncover, true), dp(110), dp(46));
        LayoutParams extra = new LayoutParams(dp(92),dp(46));
        extra.leftMargin = dp(12);
        actions.addView(action("Quit Game", quit, false), extra);
        addView(actions);
    }

    private int dp(int n) { return Math.round(n*getResources().getDisplayMetrics().density); }
    private TextView text(String value, float size, int tint, boolean bold) {
        TextView label = new TextView(getContext());
        label.setText(value);
        label.setTextColor(tint);
        label.setTextSize(size);
        if (bold) label.setTypeface(Typeface.DEFAULT_BOLD);
        return label;
    }
    private Button action(String name, Runnable fn, boolean primary) {
        Button button = new Button(getContext());
        button.setText(name);
        button.setTextColor(primary ? 0xff0c1a25 : 0xffe4f1f7);
        button.setFocusable(false);
        button.setTextSize(14);
        button.setPadding(0,0,0,0);
        GradientDrawable background = new GradientDrawable();
        background.setColor(primary ? MINT : 0xff20303e);
        background.setCornerRadius(dp(10));
        button.setBackground(background);
        button.setOnClickListener(v -> fn.run());
        return button;
    }

    @Override protected void onAttachedToWindow() {
        super.onAttachedToWindow();
        post(tick);
    }
    @Override protected void onDetachedFromWindow() {
        removeCallbacks(tick);
        super.onDetachedFromWindow();
    }
    @Override protected void onSizeChanged(int w,int h,int oldWidth,int oldHeight) {
        super.onSizeChanged(w,h,oldWidth,oldHeight);
        setPadding(w/11,0,w/4,0);
        paint.setShader(new LinearGradient(0,0,w,h,0xff09111c,0xff173246, Shader.TileMode.CLAMP));
    }
    @Override protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        float w=getWidth(), h=getHeight();
        canvas.drawRect(0,0,w,h,paint);
        canvas.save();
        canvas.translate(w*.85f,h*.5f);
        canvas.skew(-.46f,0);
        canvas.clipRect(-w*.16f,-h*.5f,w*.18f,h*.5f);
        canvas.drawColor(0x0d93eeff);
        canvas.clipRect(-w*.04f,-h*.5f,w*.09f,h*.5f);
        canvas.drawColor(0x32adffd7);
        canvas.clipRect(w*.056f,-h*.5f,w*.07f,h*.5f);
        canvas.drawColor(MINT);
        canvas.restore();
    }
}
