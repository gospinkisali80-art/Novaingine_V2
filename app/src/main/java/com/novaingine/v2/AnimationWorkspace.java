package com.novaingine.v2;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.View;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.SeekBar;
import android.widget.Spinner;
import android.widget.ArrayAdapter;
import android.widget.TextView;
import android.widget.Toast;
import android.os.Handler;
import android.os.Looper;

import java.util.Locale;

public final class AnimationWorkspace extends FrameLayout {
    private static final int PANEL = 0xF019202A;
    private final Activity activity;
    private final EngineSurface engine;
    private final Runnable onExit;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private final Spinner clipSpinner;
    private SeekBar timeline;
    private final TextView frameLabel;
    private final TextView status;
    private final TextView playButton;
    private boolean playing;
    private boolean updatingTimeline;
    private float duration = 5.0f;
    private float fps = 30.0f;

    private final Runnable pollState = new Runnable() {
        @Override public void run() {
            engine.animationGetState(state -> {
                if (state == null || state.length < 8) return;
                duration = Math.max(0.1f, state[0]);
                fps = Math.max(1.0f, state[1]);
                playing = state[4] >= 0.5f;
                playButton.setText(playing ? "PAUSE" : "PLAY");
                int frame = Math.max(0, Math.round(state[3]));
                if (playing && !updatingTimeline) {
                    updatingTimeline = true;
                    timeline.setProgress(Math.min(timeline.getMax(), frame));
                    frameLabel.setText("FRAME " + frame);
                    updatingTimeline = false;
                }
                status.setText(String.format(Locale.US,
                        "FRAME %.0f / %.0f   •   %.0f KEY(S) ON SELECTED OBJECT",
                        state[3], duration * fps, state[7]));
            });
            handler.postDelayed(this, 250L);
        }
    };

    public AnimationWorkspace(Activity activity, EngineSurface engine, Runnable onExit) {
        super(activity);
        this.activity = activity;
        this.engine = engine;
        this.onExit = onExit;
        setBackgroundColor(Color.TRANSPARENT);

        LinearLayout root = new LinearLayout(activity);
        root.setOrientation(LinearLayout.VERTICAL);
        addView(root, new FrameLayout.LayoutParams(LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        LinearLayout top = new LinearLayout(activity);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.setPadding(dp(7), dp(4), dp(7), dp(4));
        top.setBackgroundColor(PANEL);
        root.addView(top, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(48)));

        TextView home = button("NOVA", 55);
        top.addView(home);
        home.setOnClickListener(v -> close());

        TextView title = text("ANIMATION", 12, Color.WHITE, true);
        title.setGravity(Gravity.CENTER);
        top.addView(title, new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1));

        TextView objects = button("OBJECT", 66);
        top.addView(objects);
        objects.setOnClickListener(v -> showObjectPicker());

        clipSpinner = new Spinner(activity);
        top.addView(clipSpinner, new LinearLayout.LayoutParams(dp(132), dp(40)));
        clipSpinner.setOnItemSelectedListener(new android.widget.AdapterView.OnItemSelectedListener() {
            private boolean first = true;
            @Override public void onItemSelected(android.widget.AdapterView<?> parent, View view, int position, long id) {
                if (first) { first = false; return; }
                engine.animationSetPlaying(false);
                engine.animationSelectClip(position);
                timeline.setProgress(0);
                engine.animationSetTime(0.0f);
            }
            @Override public void onNothingSelected(android.widget.AdapterView<?> parent) {}
        });

        TextView newClip = button("NEW", 48);
        top.addView(newClip);
        newClip.setOnClickListener(v -> showNewClipDialog());

        TextView pose = button("POSE", 54);
        top.addView(pose);
        pose.setOnClickListener(v -> showPoseEditor());

        TextView save = button("SAVE", 54);
        top.addView(save);
        save.setOnClickListener(v -> {
            if (activity instanceof MainActivity) ((MainActivity) activity).saveProjectFromMeshy3D();
        });

        FrameLayout viewportSpace = new FrameLayout(activity);
        viewportSpace.setBackgroundColor(Color.TRANSPARENT);
        root.addView(viewportSpace, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, 0, 1));

        LinearLayout bottom = new LinearLayout(activity);
        bottom.setOrientation(LinearLayout.VERTICAL);
        bottom.setPadding(dp(10), dp(8), dp(10), dp(8));
        bottom.setBackgroundColor(PANEL);
        root.addView(bottom, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(112)));

        LinearLayout controls = new LinearLayout(activity);
        controls.setGravity(Gravity.CENTER_VERTICAL);
        bottom.addView(controls, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(42)));

        TextView previous = button("◀", 42);
        controls.addView(previous);
        previous.setOnClickListener(v -> stepFrame(-1));

        frameLabel = text("FRAME 0", 11, Color.WHITE, true);
        frameLabel.setGravity(Gravity.CENTER);
        controls.addView(frameLabel, new LinearLayout.LayoutParams(dp(78), LayoutParams.MATCH_PARENT));

        TextView next = button("▶", 42);
        controls.addView(next);
        next.setOnClickListener(v -> stepFrame(1));

        TextView key = button("KEY +", 62);
        controls.addView(key);
        key.setOnClickListener(v -> engine.animationAddKeyframe(currentTime(),
                ok -> toast(ok ? "Keyframe added" : "Select an object and create/select a clip first.")));

        TextView delete = button("KEY −", 62);
        controls.addView(delete);
        delete.setOnClickListener(v -> engine.animationDeleteKeyframe(currentTime(),
                ok -> toast(ok ? "Keyframe removed" : "No keyframe at this frame.")));

        playButton = button("PLAY", 58);
        controls.addView(playButton);
        playButton.setOnClickListener(v -> {
            playing = !playing;
            engine.animationSetPlaying(playing);
            playButton.setText(playing ? "PAUSE" : "PLAY");
        });

        TextView stop = button("STOP", 56);
        controls.addView(stop);
        stop.setOnClickListener(v -> {
            playing = false;
            engine.animationSetPlaying(false);
            engine.animationSetPreview(false);
            engine.animationSetTime(0.0f);
            timeline.setProgress(0);
            frameLabel.setText("FRAME 0");
            playButton.setText("PLAY");
        });

        timeline = new SeekBar(activity);
        timeline.setMax(Math.round(duration * fps));
        bottom.addView(timeline, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(34)));
        timeline.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                if (!fromUser || updatingTimeline) return;
                frameLabel.setText("FRAME " + progress);
                engine.animationSetPreview(true);
                engine.animationSetTime(progress / fps);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {
                if (playing) {
                    playing = false;
                    engine.animationSetPlaying(false);
                    playButton.setText("PLAY");
                }
            }
            @Override public void onStopTrackingTouch(SeekBar bar) {}
        });

        status = text("Select an object • create a clip • set a pose • add keyframes.", 10, 0xFFCAD2DC, false);
        bottom.addView(status);

        engine.animationGetClipNames(names -> {
            if (names == null || names.length == 0) {
                engine.animationCreateClip("Animation", 5.0f, 30.0f, true, ok -> {
                    if (ok) refreshClips(); else toast("Could not create animation clip.");
                });
            } else setClipNames(names);
        });
        handler.post(pollState);
    }

    private void showObjectPicker() {
        String[] objects = engine.getSceneObjects();
        if (objects == null || objects.length == 0) {
            toast("This project has no scene objects yet.");
            return;
        }
        String[] labels = new String[objects.length];
        int[] ids = new int[objects.length];
        for (int i = 0; i < objects.length; i++) {
            String row = objects[i] == null ? "" : objects[i];
            int split = row.indexOf('|');
            try { ids[i] = Integer.parseInt(split < 0 ? row : row.substring(0, split)); }
            catch (NumberFormatException ignored) { ids[i] = 0; }
            labels[i] = split < 0 ? row : row.substring(split + 1);
        }
        new AlertDialog.Builder(activity).setTitle("Choose animated object")
                .setItems(labels, (d, which) -> {
                    if (ids[which] > 0) {
                        engine.selectObjectById(ids[which]);
                        status.setText("Selected: " + labels[which] + " • add or edit its keyframes.");
                    }
                }).setNegativeButton("CANCEL", null).show();
    }

    private void refreshClips() { engine.animationGetClipNames(this::setClipNames); }

    private void setClipNames(String[] names) {
        if (names == null || names.length == 0) return;
        ArrayAdapter<String> adapter = new ArrayAdapter<>(activity,
                android.R.layout.simple_spinner_item, names);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        clipSpinner.setAdapter(adapter);
        engine.animationGetState(state -> {
            if (state == null || state.length < 8) return;
            int active = Math.max(0, Math.min(names.length - 1, Math.round(state[5])));
            clipSpinner.setSelection(active);
            duration = Math.max(0.1f, state[0]);
            fps = Math.max(1.0f, state[1]);
            updatingTimeline = true;
            timeline.setMax(Math.max(1, Math.round(duration * fps)));
            timeline.setProgress(Math.max(0, Math.round(state[2] * fps)));
            frameLabel.setText("FRAME " + Math.round(state[3]));
            updatingTimeline = false;
        });
    }

    private void stepFrame(int amount) {
        int frame = Math.max(0, Math.min(timeline.getMax(), timeline.getProgress() + amount));
        timeline.setProgress(frame);
        frameLabel.setText("FRAME " + frame);
        engine.animationSetPreview(true);
        engine.animationSetTime(frame / fps);
    }

    private float currentTime() { return timeline.getProgress() / Math.max(1.0f, fps); }

    private void showNewClipDialog() {
        LinearLayout form = new LinearLayout(activity);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setPadding(dp(16), dp(8), dp(16), dp(4));
        EditText name = field("Walk Cycle"), seconds = field("5"), rate = field("30");
        android.widget.CheckBox loop = new android.widget.CheckBox(activity);
        loop.setText("Loop clip");
        loop.setChecked(true);
        form.addView(label("Clip name")); form.addView(name);
        form.addView(label("Duration (seconds)")); form.addView(seconds);
        form.addView(label("Frames per second")); form.addView(rate);
        form.addView(loop);
        new AlertDialog.Builder(activity).setTitle("Create Animation Clip").setView(form)
                .setPositiveButton("CREATE", (d, w) -> {
                    try {
                        float durationValue = Float.parseFloat(seconds.getText().toString().trim());
                        float fpsValue = Float.parseFloat(rate.getText().toString().trim());
                        engine.animationSetPreview(false);
                        engine.animationCreateClip(name.getText().toString().trim(),
                                durationValue, fpsValue, loop.isChecked(), ok -> {
                                    if (ok) refreshClips(); else toast("Duration must be 0.1–3600s and FPS 1–240.");
                                });
                    } catch (NumberFormatException error) { toast("Enter valid duration and FPS numbers."); }
                }).setNegativeButton("CANCEL", null).show();
    }

    private void showPoseEditor() {
        float[] values = engine.getSelectedTransform();
        if (values == null || values.length < 9) {
            toast("Select a scene object first.");
            return;
        }
        String[] labels = {"Position X","Position Y","Position Z",
                "Rotation X","Rotation Y","Rotation Z","Scale X","Scale Y","Scale Z"};
        LinearLayout form = new LinearLayout(activity);
        form.setOrientation(LinearLayout.VERTICAL);
        form.setPadding(dp(16), dp(8), dp(16), dp(4));
        EditText[] fields = new EditText[9];
        for (int i = 0; i < fields.length; i++) {
            form.addView(label(labels[i]));
            fields[i] = field(String.format(Locale.US, "%.3f", values[i]));
            form.addView(fields[i]);
        }
        new AlertDialog.Builder(activity).setTitle("Edit Selected Object Pose")
                .setView(form).setPositiveButton("APPLY", (d, w) -> {
                    float[] updated = values.clone();
                    try {
                        for (int i = 0; i < updated.length; i++)
                            updated[i] = Float.parseFloat(fields[i].getText().toString().trim());
                        for (int i = 6; i < 9; i++) updated[i] = Math.max(0.01f, updated[i]);
                        engine.animationApplyPose(updated);
                        toast("Pose applied. Add a keyframe at the current frame.");
                    } catch (NumberFormatException error) {
                        toast("Enter valid numbers in every transform field.");
                    }
                }).setNegativeButton("CANCEL", null).show();
    }

    private EditText field(String value) {
        EditText input = new EditText(activity);
        input.setSingleLine(true);
        input.setText(value);
        input.setTextColor(Color.BLACK);
        input.setInputType(android.text.InputType.TYPE_CLASS_NUMBER |
                android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL |
                android.text.InputType.TYPE_NUMBER_FLAG_SIGNED);
        return input;
    }

    private TextView label(String value) { return text(value, 11, Color.DKGRAY, false); }

    private TextView button(String value, int widthDp) {
        TextView view = text(value, 10, Color.WHITE, true);
        view.setGravity(Gravity.CENTER);
        view.setPadding(dp(5), dp(4), dp(5), dp(4));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(0xFF35414E);
        bg.setCornerRadius(dp(6));
        view.setBackground(bg);
        view.setLayoutParams(new LinearLayout.LayoutParams(dp(widthDp), dp(38)));
        return view;
    }

    private TextView text(String value, int size, int color, boolean bold) {
        TextView view = new TextView(activity);
        view.setText(value);
        view.setTextColor(color);
        view.setTextSize(size);
        if (bold) view.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        return view;
    }

    private void toast(String message) {
        Toast.makeText(activity, message, Toast.LENGTH_SHORT).show();
    }

    private int dp(float value) {
        return (int)(value * getResources().getDisplayMetrics().density + 0.5f);
    }

    public void exit() { close(); }

    private void close() {
        handler.removeCallbacks(pollState);
        playing = false;
        engine.animationSetPlaying(false);
        engine.animationSetPreview(false);
        onExit.run();
    }
}
