package com.novaingine.v2;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.TextView;

/** Full-screen finger-painted terrain sculpt overlay. */
public final class TerrainBrushOverlay extends FrameLayout {
    private final EngineSurface engine;
    private final Runnable onClose;
    private final BrushSurface brushSurface;
    private final float density;
    private float radius = 3.0f;
    private float strength = 0.45f;
    private int mode = 0;
    private int falloff = 0;
    private boolean strokeActive;
    private TextView[] modeButtons;

    public TerrainBrushOverlay(Context context, EngineSurface engine, Runnable onClose) {
        super(context);
        this.engine = engine;
        this.onClose = onClose;
        density = getResources().getDisplayMetrics().density;
        setBackgroundColor(Color.TRANSPARENT);
        setClickable(true);

        brushSurface = new BrushSurface(context);
        addView(brushSurface, new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        LinearLayout panel = new LinearLayout(context);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(10), dp(8), dp(10), dp(8));
        panel.setClickable(true);
        panel.setBackground(roundRect(0xEE172330, dp(12)));
        FrameLayout.LayoutParams panelParams = new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        panelParams.setMargins(dp(8), dp(8), dp(8), 0);
        addView(panel, panelParams);

        LinearLayout heading = new LinearLayout(context);
        heading.setGravity(Gravity.CENTER_VERTICAL);
        TextView title = label("TERRAIN BRUSH", 0xFFF2F7FC, 13, true);
        heading.addView(title, new LinearLayout.LayoutParams(0, dp(34), 1));
        TextView close = label("EXIT  ✕", 0xFFFFFFFF, 11, true);
        close.setGravity(Gravity.CENTER);
        close.setPadding(dp(12), 0, dp(12), 0);
        close.setBackground(roundRect(0xFF36516B, dp(8)));
        close.setOnClickListener(v -> closeBrush());
        heading.addView(close, new LinearLayout.LayoutParams(LayoutParams.WRAP_CONTENT, dp(34)));
        panel.addView(heading);

        LinearLayout modes = new LinearLayout(context);
        modes.setOrientation(LinearLayout.VERTICAL);
        modes.setGravity(Gravity.CENTER_VERTICAL);
        modeButtons = new TextView[6];
        String[][] modeNames = {{"RAISE", "LOWER", "SMOOTH"}, {"FLATTEN", "ERODE", "TERRACE"}};
        for (int row = 0; row < modeNames.length; row++) {
            LinearLayout modeRow = new LinearLayout(context);
            modeRow.setGravity(Gravity.CENTER_VERTICAL);
            for (int col = 0; col < modeNames[row].length; col++) {
                final int selectedMode = row * 3 + col;
                TextView button = label(modeNames[row][col], Color.WHITE, 10, true);
                button.setGravity(Gravity.CENTER);
                button.setPadding(dp(4), 0, dp(4), 0);
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dp(34), 1);
                lp.setMargins(dp(2), dp(3), dp(2), dp(3));
                modeRow.addView(button, lp);
                modeButtons[selectedMode] = button;
                button.setOnClickListener(v -> setMode(selectedMode));
            }
            modes.addView(modeRow);
        }
        panel.addView(modes);
        setMode(0);

        TextView falloffTitle = label("BRUSH FALLOFF", 0xFFD5E1EC, 10, true);
        falloffTitle.setPadding(dp(2), dp(5), 0, 0);
        panel.addView(falloffTitle);
        LinearLayout falloffs = new LinearLayout(context);
        falloffs.setGravity(Gravity.CENTER_VERTICAL);
        String[] falloffNames = {"SOFT", "LINEAR", "HARD"};
        TextView[] falloffButtons = new TextView[3];
        for (int i = 0; i < falloffNames.length; i++) {
            final int selectedFalloff = i;
            TextView button = label(falloffNames[i], Color.WHITE, 10, true);
            button.setGravity(Gravity.CENTER);
            button.setBackground(roundRect(i == 0 ? 0xFF1678B8 : 0xFF2B3948, dp(7)));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, dp(32), 1);
            lp.setMargins(dp(2), dp(3), dp(2), dp(3));
            falloffs.addView(button, lp);
            falloffButtons[i] = button;
            button.setOnClickListener(v -> {
                falloff = selectedFalloff;
                for (int j = 0; j < falloffButtons.length; j++) {
                    falloffButtons[j].setBackground(roundRect(j == falloff ? 0xFF1678B8 : 0xFF2B3948, dp(7)));
                }
            });
        }
        panel.addView(falloffs);

        addSlider(panel, "BRUSH SIZE", 100, 14, progress -> {
            radius = 0.5f + progress / 100.0f * 17.5f;
            brushSurface.invalidate();
        });
        addSlider(panel, "STRENGTH", 100, 44, progress -> {
            strength = 0.02f + progress / 100.0f * 0.98f;
        });

        TextView hint = label("Drag on the terrain to sculpt. Use two fingers only for camera navigation after closing this brush.", 0xFFB9C7D5, 10, false);
        hint.setPadding(dp(2), dp(4), dp(2), 0);
        panel.addView(hint);
    }

    private interface SliderChange { void changed(int progress); }

    private void addSlider(LinearLayout parent, String name, int max, int initial,
                           SliderChange callback) {
        TextView caption = label(name, 0xFFD5E1EC, 10, true);
        caption.setPadding(dp(2), dp(3), 0, 0);
        parent.addView(caption);
        SeekBar bar = new SeekBar(getContext());
        bar.setMax(max);
        bar.setProgress(initial);
        parent.addView(bar, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(30)));
        bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                callback.changed(progress);
            }
            @Override public void onStartTrackingTouch(SeekBar seekBar) {}
            @Override public void onStopTrackingTouch(SeekBar seekBar) {}
        });
    }

    private void setMode(int value) {
        mode = value;
        if (modeButtons == null) return;
        for (int i = 0; i < modeButtons.length; i++) {
            modeButtons[i].setBackground(roundRect(i == mode ? 0xFF1678B8 : 0xFF2B3948, dp(7)));
        }
        brushSurface.invalidate();
    }

    private void closeBrush() {
        if (strokeActive) {
            strokeActive = false;
            engine.endTerrainStroke();
        }
        if (onClose != null) onClose.run();
    }

    private int dp(float value) { return (int)(value * density + 0.5f); }

    private TextView label(String value, int color, float size, boolean bold) {
        TextView view = new TextView(getContext());
        view.setText(value);
        view.setTextColor(color);
        view.setTextSize(size);
        if (bold) view.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        return view;
    }

    private GradientDrawable roundRect(int color, float radiusPx) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(color);
        drawable.setCornerRadius(radiusPx);
        return drawable;
    }

    private final class BrushSurface extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private float cursorX = -1, cursorY = -1;
        private boolean cursorVisible;

        BrushSurface(Context context) {
            super(context);
            setLayerType(View.LAYER_TYPE_HARDWARE, null);
        }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            if (!cursorVisible) return;
            float r = Math.max(dp(14), Math.min(dp(220), radius * dp(9)));
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(0x183BB9F5);
            canvas.drawCircle(cursorX, cursorY, r, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(dp(1.6f));
            paint.setColor(0xFF7DD3FC);
            canvas.drawCircle(cursorX, cursorY, r, paint);
            paint.setStrokeWidth(dp(1));
            paint.setColor(0xAAFFFFFF);
            canvas.drawCircle(cursorX, cursorY, dp(3), paint);
            paint.setStyle(Paint.Style.FILL);
        }

        @Override public boolean onTouchEvent(MotionEvent event) {
            int action = event.getActionMasked();
            if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_MOVE) {
                if (event.getPointerCount() != 1) return true;
                cursorX = event.getX(0);
                cursorY = event.getY(0);
                cursorVisible = true;
                if (action == MotionEvent.ACTION_DOWN) {
                    strokeActive = true;
                    engine.beginTerrainStroke();
                }
                engine.sculptTerrainAtScreenFromView(
                        cursorX, cursorY, this, radius, strength, mode, falloff);
                invalidate();
                return true;
            }
            if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL
                    || action == MotionEvent.ACTION_POINTER_DOWN) {
                if (strokeActive) {
                    strokeActive = false;
                    engine.endTerrainStroke();
                }
                if (action == MotionEvent.ACTION_CANCEL) cursorVisible = false;
                invalidate();
                return true;
            }
            return true;
        }
    }
}
