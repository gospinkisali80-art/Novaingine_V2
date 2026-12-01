package com.novaingine.v2;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.Toast;

import java.util.ArrayList;
import java.util.Collections;

/**
 * Native Meshy3D component-editing workspace.
 *
 * Selection and topology changes are executed by the C++ engine on the
 * GLSurfaceView thread. This workspace is deliberately separate from the
 * sculpt workspace so the two mesh-authority paths cannot overlap.
 */
public final class Meshy3DModelingWorkspace extends FrameLayout {
    private static final int BG = 0xFF171B21;
    private static final int PANEL = 0xF0222933;
    private static final int ACCENT = 0xFFFFA52B;

    private final Activity activity;
    private final EngineSurface engine;
    private final Runnable onExit;
    private final ArrayList<Integer> selected = new ArrayList<>();
    private final TextView status;
    private final TextView multiButton;
    private final TextView vertexButton;
    private final TextView edgeButton;
    private final TextView faceButton;
    private int componentMode = 2;
    private boolean multiSelect;

    public Meshy3DModelingWorkspace(Activity activity, EngineSurface engine, Runnable onExit) {
        super(activity);
        this.activity = activity;
        this.engine = engine;
        this.onExit = onExit;
        setBackgroundColor(Color.TRANSPARENT);

        // Keep the current scene and camera. Only disable the sculpt input path;
        // its CPU-authoritative mesh is still protected by the native edit guard.
        engine.setSculptOptions(false, 0, 0.18f, 0.12f, 0.5f, 0, false, 1.0f);

        LinearLayout root = new LinearLayout(activity);
        root.setOrientation(LinearLayout.VERTICAL);
        addView(root, new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));

        LinearLayout top = new LinearLayout(activity);
        top.setGravity(Gravity.CENTER_VERTICAL);
        top.setPadding(dp(8), dp(4), dp(8), dp(4));
        top.setBackgroundColor(0xF0181B20);
        root.addView(top, new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, dp(46)));

        TextView home = button("⌂", 42);
        top.addView(home);
        home.setOnClickListener(v -> this.onExit.run());

        TextView title = text("MESHY3D  /  MODELLING", 12, Color.WHITE, true);
        title.setGravity(Gravity.CENTER);
        top.addView(title, new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1));

        multiButton = button("MULTI: OFF", 90);
        top.addView(multiButton);
        multiButton.setOnClickListener(v -> {
            multiSelect = !multiSelect;
            multiButton.setText(multiSelect ? "MULTI: ON" : "MULTI: OFF");
            multiButton.setTextColor(multiSelect ? ACCENT : Color.WHITE);
            status.setText(multiSelect
                    ? "Multi-selection: tap components to add or remove them."
                    : "Single-selection: the next tap replaces the selection.");
        });

        TextView clear = button("CLEAR", 62);
        top.addView(clear);
        clear.setOnClickListener(v -> clearSelection());

        LinearLayout work = new LinearLayout(activity);
        work.setOrientation(LinearLayout.HORIZONTAL);
        root.addView(work, new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, 0, 1));

        LinearLayout left = new LinearLayout(activity);
        left.setOrientation(LinearLayout.VERTICAL);
        left.setGravity(Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        left.setPadding(dp(4), dp(7), dp(4), dp(7));
        left.setBackgroundColor(PANEL);
        work.addView(left, new LinearLayout.LayoutParams(dp(72), LayoutParams.MATCH_PARENT));

        vertexButton = button("VERTEX", 62);
        edgeButton = button("EDGE", 62);
        faceButton = button("FACE", 62);
        left.addView(vertexButton, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(44)));
        left.addView(edgeButton, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(44)));
        left.addView(faceButton, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(44)));
        vertexButton.setOnClickListener(v -> setComponentMode(0));
        edgeButton.setOnClickListener(v -> setComponentMode(1));
        faceButton.setOnClickListener(v -> setComponentMode(2));
        updateModeButtons();

        FrameLayout viewportTouch = new FrameLayout(activity);
        viewportTouch.setBackgroundColor(Color.TRANSPARENT);
        work.addView(viewportTouch, new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1));

        TextView instruction = text("TAP A MESH COMPONENT TO SELECT\nTwo fingers: orbit / zoom", 12, 0xFFB8C2CF, true);
        instruction.setGravity(Gravity.CENTER);
        instruction.setAlpha(0.82f);
        viewportTouch.addView(instruction, new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        instruction.setClickable(false);

        status = text("FACE MODE  •  Select a mesh component in the viewport.", 11, Color.WHITE, false);
        status.setPadding(dp(8), dp(8), dp(8), dp(8));
        status.setBackgroundColor(0xDD252C36);
        FrameLayout.LayoutParams statusParams = new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
        statusParams.setMargins(dp(10), 0, dp(10), dp(10));
        viewportTouch.addView(status, statusParams);
        status.setClickable(false);

        viewportTouch.setOnTouchListener((view, event) -> {
            if (event.getPointerCount() >= 2) {
                status.setText("Use the scene camera controls for orbit and zoom. Component picking uses single taps.");
                return true;
            }
            if (event.getActionMasked() == MotionEvent.ACTION_UP) {
                final float x = event.getX();
                final float y = event.getY();
                engine.pickMeshComponentFromView(x, y, viewportTouch, componentMode, result -> {
                    if (result < 0) {
                        status.setText("No editable component found. Tap a visible mesh or import / add a mesh first.");
                        return;
                    }
                    updatePickedComponent(result);
                });
            }
            return true;
        });

        LinearLayout right = new LinearLayout(activity);
        right.setOrientation(LinearLayout.VERTICAL);
        right.setPadding(dp(8), dp(8), dp(8), dp(8));
        right.setBackgroundColor(PANEL);
        work.addView(right, new LinearLayout.LayoutParams(dp(178), LayoutParams.MATCH_PARENT));

        right.addView(text("SELECTION", 10, ACCENT, true));
        TextView help = text("Vertex: points\nEdge: shared mesh edges\nFace: triangle components\n\nMulti mode toggles components on/off.", 10, 0xFFD0D7E1, false);
        help.setPadding(0, dp(6), 0, dp(12));
        right.addView(help);
        right.addView(text("EDIT OPERATIONS", 10, ACCENT, true));
        addRightAction(right, "EXTRUDE FACE", () -> requestAmount(0, "0.25"));
        addRightAction(right, "INSET FACE", () -> requestAmount(1, "0.15"));
        addRightAction(right, "BEVEL EDGE", () -> requestAmount(2, "0.05"));
        addRightAction(right, "UNDO", () -> engine.undoScene());
        addRightAction(right, "REDO", () -> engine.redoScene());
        TextView note = text("Operations modify the native mesh. Face extrusion/inset support multi-selection. Bevel currently requires one edge.", 9, 0xFF9EABB9, false);
        note.setPadding(0, dp(12), 0, 0);
        right.addView(note);

        TextView footer = text("EDIT MODE   •   V / E / F   •   SAVE WITH PROJECT", 10, 0xFFB8C2CF, true);
        footer.setGravity(Gravity.CENTER);
        footer.setBackgroundColor(0xF0181B20);
        root.addView(footer, new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, dp(28)));
    }

    private void setComponentMode(int mode) {
        componentMode = Math.max(0, Math.min(2, mode));
        clearSelection();
        updateModeButtons();
        status.setText((componentMode == 0 ? "VERTEX" : componentMode == 1 ? "EDGE" : "FACE")
                + " MODE  •  Tap components on the mesh.");
    }

    private void updateModeButtons() {
        styleMode(vertexButton, componentMode == 0);
        styleMode(edgeButton, componentMode == 1);
        styleMode(faceButton, componentMode == 2);
    }

    private void styleMode(TextView view, boolean active) {
        view.setTextColor(active ? ACCENT : Color.WHITE);
        view.setBackground(panelBackground(active ? 0xFF3A3022 : 0xFF303844));
    }

    private void updatePickedComponent(int index) {
        if (!multiSelect) selected.clear();
        if (multiSelect && selected.contains(index)) {
            selected.remove(Integer.valueOf(index));
        } else if (!selected.contains(index)) {
            selected.add(index);
        }
        Collections.sort(selected);
        pushSelection();
        status.setText(selected.size() + " component(s) selected. "
                + (multiSelect ? "Tap again to remove." : "Enable Multi to select more."));
    }

    private void clearSelection() {
        selected.clear();
        pushSelection();
        if (status != null) status.setText("Selection cleared.");
    }

    private void pushSelection() {
        int[] values = new int[selected.size()];
        for (int i = 0; i < selected.size(); i++) values[i] = selected.get(i);
        engine.setComponentSelection(componentMode, values);
    }

    private void requestAmount(int operation, String initialValue) {
        if (selected.isEmpty()) {
            Toast.makeText(activity, "Select a component first.", Toast.LENGTH_SHORT).show();
            return;
        }
        if ((operation == 0 || operation == 1) && componentMode != 2) {
            Toast.makeText(activity, "Extrude and Inset need Face selection.", Toast.LENGTH_SHORT).show();
            return;
        }
        if (operation == 2 && componentMode != 1) {
            Toast.makeText(activity, "Bevel needs Edge selection.", Toast.LENGTH_SHORT).show();
            return;
        }
        if (operation == 2 && selected.size() != 1) {
            Toast.makeText(activity, "Select one edge for Bevel. Multi-edge bevel needs a shared-corner solver.", Toast.LENGTH_LONG).show();
            return;
        }

        EditText amountInput = new EditText(activity);
        amountInput.setSingleLine(true);
        amountInput.setInputType(android.text.InputType.TYPE_CLASS_NUMBER
                | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL
                | android.text.InputType.TYPE_NUMBER_FLAG_SIGNED);
        amountInput.setText(initialValue);
        amountInput.setSelectAllOnFocus(true);
        int padding = dp(18);
        FrameLayout holder = new FrameLayout(activity);
        holder.setPadding(padding, dp(6), padding, dp(2));
        holder.addView(amountInput, new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, dp(48)));
        new AlertDialog.Builder(activity)
                .setTitle(operation == 0 ? "Extrude distance" : operation == 1 ? "Inset amount" : "Bevel width")
                .setView(holder)
                .setNegativeButton("CANCEL", null)
                .setPositiveButton("APPLY", (dialog, which) -> {
                    final float amount;
                    try { amount = Float.parseFloat(amountInput.getText().toString().trim()); }
                    catch (Exception e) {
                        Toast.makeText(activity, "Enter a valid number.", Toast.LENGTH_SHORT).show();
                        return;
                    }
                    if (!Float.isFinite(amount) || amount <= 0.0f || amount > 5.0f) {
                        Toast.makeText(activity, "Use a value greater than zero and no more than 5.", Toast.LENGTH_SHORT).show();
                        return;
                    }
                    int[] ids = new int[selected.size()];
                    for (int i = 0; i < selected.size(); i++) ids[i] = selected.get(i);
                    engine.modelSelectedMeshBatch(operation, ids, amount, result -> {
                        if (result > 0) {
                            selected.clear();
                            pushSelection();
                            status.setText("Mesh updated. " + result + " component operation(s) applied.");
                        } else if (result == -5) {
                            status.setText("This is the active sculpt mesh. Switch to Sculpt workspace; topology edits are guarded until mesh synchronization is implemented.");
                        } else if (result == -8) {
                            status.setText("This operation currently accepts one selected component.");
                        } else {
                            status.setText("Mesh operation failed (" + result + "). Selection and mesh were left unchanged.");
                        }
                    });
                }).show();
    }

    private void addRightAction(LinearLayout parent, String title, Runnable action) {
        TextView item = button(title, 0);
        item.setGravity(Gravity.CENTER);
        parent.addView(item, new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, dp(39)));
        item.setOnClickListener(v -> action.run());
    }

    private TextView button(String value, int widthDp) {
        TextView view = text(value, 10, Color.WHITE, true);
        view.setGravity(Gravity.CENTER);
        view.setPadding(dp(5), dp(4), dp(5), dp(4));
        view.setBackground(panelBackground(0xFF303844));
        if (widthDp > 0) {
            view.setLayoutParams(new LinearLayout.LayoutParams(dp(widthDp), LayoutParams.MATCH_PARENT));
        } else {
            LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                    LayoutParams.MATCH_PARENT, dp(39));
            params.setMargins(0, dp(3), 0, dp(3));
            view.setLayoutParams(params);
        }
        return view;
    }

    private TextView text(String value, float size, int color, boolean bold) {
        TextView view = new TextView(activity);
        view.setText(value);
        view.setTextSize(size);
        view.setTextColor(color);
        if (bold) view.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        return view;
    }

    private GradientDrawable panelBackground(int color) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp(6));
        return d;
    }

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
