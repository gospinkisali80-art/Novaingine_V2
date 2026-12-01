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
import android.widget.ScrollView;

public final class Meshy3DModelingWorkspace extends FrameLayout {
    private static final int PANEL = 0xF0222933;
    private static final int ACCENT = 0xFFFFA52B;

    private final Activity activity;
    private final EngineSurface engine;
    private final Runnable onExit;
    private final Runnable onPlay;
    private final TextView status;
    private final TextView multiButton;
    private final TextView vertexButton;
    private final TextView edgeButton;
    private final TextView faceButton;
    private final TextView placeButton;
    private final TextView instruction;
    private int componentMode = 2;
    private int selectedCount;
    private boolean multiSelect;
    private boolean placementMode;
    private boolean placementPointerActive;

    public Meshy3DModelingWorkspace(Activity activity, EngineSurface engine, Runnable onExit, Runnable onPlay) {
        super(activity);
        this.activity = activity;
        this.engine = engine;
        this.onExit = onExit;
        this.onPlay = onPlay;
        setBackgroundColor(Color.TRANSPARENT);

        engine.setSculptOptions(false, 0, 0.18f, 0.12f, 0.5f, 0, false, 1.0f);
        engine.setModelingMode(true);
        engine.setComponentSelectionMode(componentMode);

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

        TextView home = button("NOVA", 54);
        top.addView(home);
        home.setOnClickListener(v -> {
            engine.endObjectPlacement();
            this.onExit.run();
        });

        TextView play = button("PLAY", 54);
        top.addView(play);
        play.setOnClickListener(v -> {
            engine.endObjectPlacement();
            this.onPlay.run();
        });

        TextView title = text("MESHY3D  /  EDIT MODE", 12, Color.WHITE, true);
        title.setGravity(Gravity.CENTER);
        top.addView(title, new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1));

        status = text("FACE MODE  •  Select a planar mesh region in the viewport.", 11, Color.WHITE, false);

        TextView importButton = button("IMPORT", 64);
        top.addView(importButton);
        importButton.setOnClickListener(v -> {
            if (activity instanceof MainActivity) {
                ((MainActivity) activity).openSculptAssetPicker();
                status.setText("Choose a GLB model. Imported mesh parts are added to this shared scene.");
            }
        });

        TextView exportButton = button("EXPORT", 62);
        top.addView(exportButton);
        exportButton.setOnClickListener(v -> {
            if (activity instanceof MainActivity) {
                ((MainActivity) activity).exportSelectedMeshFromMeshy3D();
            }
        });

        TextView saveButton = button("SAVE", 52);
        top.addView(saveButton);
        saveButton.setOnClickListener(v -> {
            if (activity instanceof MainActivity) {
                ((MainActivity) activity).saveProjectFromMeshy3D();
            }
        });

        TextView sceneObjectsButton = button("OBJECTS", 68);
        top.addView(sceneObjectsButton);
        sceneObjectsButton.setOnClickListener(v -> showSceneObjectPicker());

        placeButton = button("DRAG OFF", 76);
        top.addView(placeButton);
        placeButton.setOnClickListener(v -> togglePlacementMode());

        multiButton = button("MULTI: OFF", 86);
        top.addView(multiButton);
        multiButton.setOnClickListener(v -> {
            multiSelect = !multiSelect;
            multiButton.setText(multiSelect ? "MULTI: ON" : "MULTI: OFF");
            multiButton.setTextColor(multiSelect ? ACCENT : Color.WHITE);
            engine.clearComponentSelection();
            selectedCount = 0;
            status.setText(multiSelect
                    ? "Multi-selection enabled. Tap components to add or toggle them."
                    : "Single-selection enabled. The next tap replaces the selection.");
        });

        TextView clear = button("CLEAR", 56);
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
        edgeButton.setPadding(dp(5), dp(4), dp(5), dp(4));
        left.addView(edgeButton, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(44)));
        left.addView(faceButton, new LinearLayout.LayoutParams(LayoutParams.MATCH_PARENT, dp(44)));
        vertexButton.setOnClickListener(v -> setComponentMode(0));
        edgeButton.setOnClickListener(v -> setComponentMode(1));
        faceButton.setOnClickListener(v -> setComponentMode(2));
        updateModeButtons();

        FrameLayout viewportTouch = new FrameLayout(activity);
        viewportTouch.setBackgroundColor(Color.TRANSPARENT);
        work.addView(viewportTouch, new LinearLayout.LayoutParams(0, LayoutParams.MATCH_PARENT, 1));

        instruction = text("TAP THE MESH TO SELECT\nTwo fingers: orbit / zoom", 12, 0xFFB8C2CF, true);
        instruction.setGravity(Gravity.CENTER);
        instruction.setAlpha(0.72f);
        viewportTouch.addView(instruction, new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.MATCH_PARENT));
        instruction.setClickable(false);

        status.setPadding(dp(8), dp(8), dp(8), dp(8));
        status.setBackgroundColor(0xDD252C36);
        FrameLayout.LayoutParams statusParams = new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT, Gravity.BOTTOM);
        statusParams.setMargins(dp(10), 0, dp(10), dp(10));
        viewportTouch.addView(status, statusParams);
        status.setClickable(false);

        viewportTouch.setOnTouchListener((view, event) -> {
            int action = event.getActionMasked();
            if (event.getPointerCount() >= 2) {
                if (placementPointerActive) {
                    placementPointerActive = false;
                    engine.endObjectPlacement();
                }
                forwardCameraGesture(event, viewportTouch);
                status.setText("Camera navigation: pinch to zoom and drag two fingers to pan.");
                return true;
            }

            if (placementMode) {
                if (action == MotionEvent.ACTION_DOWN) {
                    placementPointerActive = true;
                    engine.beginObjectPlacementFromView(event.getX(), event.getY(), viewportTouch,
                            started -> {
                                if (!started) {
                                    placementPointerActive = false;
                                    status.setText("Choose a scene object with OBJECTS, then drag it in the viewport.");
                                }
                            });
                    return true;
                }
                if (action == MotionEvent.ACTION_MOVE && placementPointerActive) {
                    engine.updateObjectPlacementFromView(event.getX(), event.getY(), viewportTouch);
                    return true;
                }
                if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_CANCEL) {
                    if (placementPointerActive) {
                        placementPointerActive = false;
                        engine.endObjectPlacement();
                        status.setText("Object placement finished. It remains in the shared Novaingine scene.");
                    }
                    return true;
                }
                return true;
            }

            if (action == MotionEvent.ACTION_UP) {
                final float x = event.getX();
                final float y = event.getY();
                engine.pickMeshComponentFromView(x, y, viewportTouch, componentMode,
                        multiSelect, result -> {
                            if (result < 0) {
                                status.setText(componentMode == 0 ? "No vertex hit. Tap close to a visible mesh corner." : componentMode == 1 ? "No edge hit. Tap close to a visible mesh edge." : "No face hit. Tap the visible surface of the selected mesh.");
                            } else {
                                selectedCount = result;
                                status.setText(selectedCount + " component(s) selected. "
                                        + (multiSelect ? "Tap again to toggle a component." : "Enable Multi to add more."));
                            }
                        });
            }
            return true;
        });

        ScrollView rightScroll = new ScrollView(activity);
        rightScroll.setFillViewport(true);
        rightScroll.setBackgroundColor(PANEL);
        work.addView(rightScroll, new LinearLayout.LayoutParams(dp(178), LayoutParams.MATCH_PARENT));

        LinearLayout right = new LinearLayout(activity);
        right.setOrientation(LinearLayout.VERTICAL);
        right.setPadding(dp(8), dp(8), dp(8), dp(8));
        rightScroll.addView(right, new ScrollView.LayoutParams(
                LayoutParams.MATCH_PARENT, LayoutParams.WRAP_CONTENT));

        right.addView(text("SELECTION", 10, ACCENT, true));
        TextView help = text("Vertex: mesh points\nEdge: shared mesh edges\nFace: connected planar regions\n\nMulti mode toggles components on/off.", 10, 0xFFD0D7E1, false);
        help.setPadding(0, dp(6), 0, dp(12));
        right.addView(help);
        right.addView(text("EDIT OPERATIONS", 10, ACCENT, true));
        addRightAction(right, "EXTRUDE FACE", () -> requestAmount(0, "0.25"));
        addRightAction(right, "INSET FACE", () -> requestAmount(1, "0.15"));
        addRightAction(right, "BEVEL EDGE", () -> requestAmount(2, "0.05"));
        right.addView(text("TRANSFORM SELECTION", 10, ACCENT, true));
        addRightAction(right, "MOVE", () -> requestTransform(0));
        addRightAction(right, "ROTATE", () -> requestTransform(1));
        addRightAction(right, "SCALE", () -> requestTransform(2));
        right.addView(text("MATERIAL", 10, ACCENT, true));
        addRightAction(right, "EDIT PBR MATERIAL", this::openMaterialEditor);
        addRightAction(right, "UNDO", () -> engine.undoScene());
        addRightAction(right, "REDO", () -> engine.redoScene());
        TextView note = text("Native mesh edits, component transforms and per-object PBR base colour, roughness and metallic. Material values are saved with the project.", 9, 0xFF9EABB9, false);
        note.setPadding(0, dp(12), 0, 0);
        right.addView(note);

        TextView footer = text("SHARED NOVA SCENE   •   DRAG ON TO PLACE OBJECTS   •   V / E / F", 10, 0xFFB8C2CF, true);
        footer.setGravity(Gravity.CENTER);
        footer.setBackgroundColor(0xF0181B20);
        root.addView(footer, new LinearLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, dp(28)));
    }

    private void togglePlacementMode() {
        placementMode = !placementMode;
        placeButton.setText(placementMode ? "DRAG ON" : "DRAG OFF");
        placeButton.setTextColor(placementMode ? ACCENT : Color.WHITE);
        instruction.setText(placementMode
                ? "DRAG THE SELECTED OBJECT\nOne finger: place  •  Two fingers: orbit / zoom"
                : "TAP THE MESH TO SELECT\nTwo fingers: orbit / zoom");
        if (!placementMode) {
            placementPointerActive = false;
            engine.endObjectPlacement();
            status.setText("Component editing mode enabled.");
        } else {
            status.setText("Choose OBJECTS, then drag the selected object to position it in the shared scene.");
        }
    }

    private void showSceneObjectPicker() {
        String[] objects = engine.getSceneObjects();
        if (objects == null || objects.length == 0) {
            new AlertDialog.Builder(activity).setTitle("Shared Scene")
                    .setMessage("There are no objects in this project scene yet.")
                    .setPositiveButton("CLOSE", null).show();
            return;
        }
        String[] labels = new String[objects.length];
        int[] ids = new int[objects.length];
        for (int i = 0; i < objects.length; i++) {
            String row = objects[i] == null ? "" : objects[i];
            int split = row.indexOf('|');
            labels[i] = split < 0 ? row : row.substring(split + 1);
            try { ids[i] = Integer.parseInt(split < 0 ? row : row.substring(0, split)); }
            catch (NumberFormatException ignored) { ids[i] = 0; }
        }
        new AlertDialog.Builder(activity)
                .setTitle("Novaingine Scene  •  " + objects.length + " objects")
                .setItems(labels, (dialog, which) -> {
                    if (ids[which] == 0) return;
                    engine.selectObjectById(ids[which]);
                    engine.clearComponentSelection();
                    selectedCount = 0;
                    engine.makeSelectedMeshEditable(result -> {
                        if (result == 1) status.setText("Selected " + labels[which] + ". This is the same saved scene object used by Novaingine.");
                        else status.setText("Selected " + labels[which] + ". Drag placement is available; mesh editing result: " + result + ".");
                    });
                })
                .setNegativeButton("CLOSE", null)
                .show();
    }

    private void forwardCameraGesture(MotionEvent event, View source) {
        int[] sourceLocation = new int[2];
        int[] targetLocation = new int[2];
        source.getLocationOnScreen(sourceLocation);
        engine.getLocationOnScreen(targetLocation);
        MotionEvent forwarded = MotionEvent.obtain(event);
        forwarded.offsetLocation(sourceLocation[0] - targetLocation[0],
                sourceLocation[1] - targetLocation[1]);
        engine.dispatchTouchEvent(forwarded);
        forwarded.recycle();
    }

    public void setSelectionCount(int count) {
        selectedCount = Math.max(0, count);
        status.setText(selectedCount + " component(s) selected.");
    }

    private void setComponentMode(int mode) {
        componentMode = Math.max(0, Math.min(2, mode));
        engine.setComponentSelectionMode(componentMode);
        selectedCount = 0;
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

    private void clearSelection() {
        selectedCount = 0;
        engine.clearComponentSelection();
        status.setText("Selection cleared.");
    }

    private void requestAmount(int operation, String initialValue) {
        if (selectedCount <= 0) {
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
                    engine.modelSelectedComponents(operation, amount, result -> {
                        if (result == 1) {
                            selectedCount = 0;
                            status.setText("Mesh updated. Topology and renderer mesh are synchronised.");
                        } else if (result == -5) {
                            status.setText("The active sculpt mesh is protected. Return to Sculpt workspace.");
                        } else if (result == -6) {
                            status.setText("Select one or more components first.");
                        } else if (result == -7) {
                            status.setText("This operation needs a different selection mode.");
                        } else {
                            status.setText("Mesh operation failed (" + result + "). The previous mesh remains active.");
                        }
                    });
                }).show();
    }

    private void openMaterialEditor() {
        engine.getSelectedMaterial(values -> {
            if (values == null || values.length < 5) {
                status.setText("Could not read the selected object's material.");
                return;
            }
            showMaterialDialog(values);
        });
    }

    private void showMaterialDialog(float[] current) {
        LinearLayout content = new LinearLayout(activity);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(18), dp(6), dp(18), dp(2));

        TextView colorLabel = text("BASE COLOUR  (#RRGGBB)", 10, 0xFF566170, true);
        content.addView(colorLabel);
        EditText colorInput = new EditText(activity);
        colorInput.setSingleLine(true);
        colorInput.setInputType(android.text.InputType.TYPE_CLASS_TEXT
                | android.text.InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS);
        colorInput.setText(String.format(java.util.Locale.US, "#%02X%02X%02X",
                Math.round(Math.max(0.0f, Math.min(1.0f, current[0])) * 255.0f),
                Math.round(Math.max(0.0f, Math.min(1.0f, current[1])) * 255.0f),
                Math.round(Math.max(0.0f, Math.min(1.0f, current[2])) * 255.0f)));
        content.addView(colorInput);

        TextView roughnessLabel = text("ROUGHNESS  (0.04–1.00)", 10, 0xFF566170, true);
        content.addView(roughnessLabel);
        EditText roughnessInput = new EditText(activity);
        roughnessInput.setSingleLine(true);
        roughnessInput.setInputType(android.text.InputType.TYPE_CLASS_NUMBER
                | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL);
        roughnessInput.setText(Float.toString(Math.max(0.04f, Math.min(1.0f, current[3]))));
        content.addView(roughnessInput);

        TextView metallicLabel = text("METALLIC  (0.00–1.00)", 10, 0xFF566170, true);
        content.addView(metallicLabel);
        EditText metallicInput = new EditText(activity);
        metallicInput.setSingleLine(true);
        metallicInput.setInputType(android.text.InputType.TYPE_CLASS_NUMBER
                | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL);
        metallicInput.setText(Float.toString(Math.max(0.0f, Math.min(1.0f, current[4]))));
        content.addView(metallicInput);

        new AlertDialog.Builder(activity)
                .setTitle("PBR Material")
                .setView(content)
                .setNegativeButton("CANCEL", null)
                .setPositiveButton("APPLY", (dialog, which) -> {
                    final int color;
                    final float roughness;
                    final float metallic;
                    try {
                        String hex = colorInput.getText().toString().trim();
                        if (!hex.matches("#[0-9A-Fa-f]{6}"))
                            throw new IllegalArgumentException("Use #RRGGBB.");
                        color = Color.parseColor(hex);
                        roughness = Float.parseFloat(roughnessInput.getText().toString().trim());
                        metallic = Float.parseFloat(metallicInput.getText().toString().trim());
                    } catch (Exception e) {
                        Toast.makeText(activity, "Check the colour and numeric values.", Toast.LENGTH_SHORT).show();
                        return;
                    }
                    if (!Float.isFinite(roughness) || roughness < 0.04f || roughness > 1.0f ||
                            !Float.isFinite(metallic) || metallic < 0.0f || metallic > 1.0f) {
                        Toast.makeText(activity, "Roughness must be 0.04–1.00 and Metallic 0.00–1.00.", Toast.LENGTH_SHORT).show();
                        return;
                    }
                    engine.setSelectedMaterial(
                            Color.red(color) / 255.0f,
                            Color.green(color) / 255.0f,
                            Color.blue(color) / 255.0f,
                            roughness, metallic,
                            success -> status.setText(success
                                    ? "PBR material updated and included in scene undo/save."
                                    : "Material update failed. Select a scene object first."));
                }).show();
    }

    private void requestTransform(int transformMode) {
        if (selectedCount <= 0) {
            Toast.makeText(activity, "Select components first.", Toast.LENGTH_SHORT).show();
            return;
        }
        final String[] axes = {"X", "Y", "Z"};
        new AlertDialog.Builder(activity)
                .setTitle("Choose transform axis")
                .setItems(axes, (dialog, which) -> requestTransformAmount(transformMode, which))
                .setNegativeButton("CANCEL", null)
                .show();
    }

    private void requestTransformAmount(int transformMode, int axis) {
        final String initial = transformMode == 0 ? "0.25"
                : transformMode == 1 ? "15" : "1.10";
        EditText amountInput = new EditText(activity);
        amountInput.setSingleLine(true);
        amountInput.setInputType(android.text.InputType.TYPE_CLASS_NUMBER
                | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL
                | android.text.InputType.TYPE_NUMBER_FLAG_SIGNED);
        amountInput.setText(initial);
        amountInput.setSelectAllOnFocus(true);
        FrameLayout holder = new FrameLayout(activity);
        holder.setPadding(dp(18), dp(6), dp(18), dp(2));
        holder.addView(amountInput, new FrameLayout.LayoutParams(
                LayoutParams.MATCH_PARENT, dp(48)));
        final String operation = transformMode == 0 ? "Move" :
                transformMode == 1 ? "Rotate (degrees)" : "Scale factor";
        new AlertDialog.Builder(activity)
                .setTitle(operation + " on " + new String[]{"X", "Y", "Z"}[axis])
                .setView(holder)
                .setNegativeButton("CANCEL", null)
                .setPositiveButton("APPLY", (dialog, which) -> {
                    final float amount;
                    try { amount = Float.parseFloat(amountInput.getText().toString().trim()); }
                    catch (Exception e) {
                        Toast.makeText(activity, "Enter a valid number.", Toast.LENGTH_SHORT).show();
                        return;
                    }
                    if (!Float.isFinite(amount) ||
                            (transformMode == 0 && (amount == 0.0f || Math.abs(amount) > 1000.0f)) ||
                            (transformMode == 1 && (amount == 0.0f || Math.abs(amount) > 3600.0f)) ||
                            (transformMode == 2 && (amount < 0.01f || amount > 100.0f))) {
                        Toast.makeText(activity, "Transform value is outside the supported range.", Toast.LENGTH_SHORT).show();
                        return;
                    }
                    engine.transformSelectedComponents(transformMode, axis, amount, result -> {
                        if (result == 1) {
                            status.setText(operation + " applied on " +
                                    new String[]{"X", "Y", "Z"}[axis] + ". Selection retained.");
                        } else {
                            status.setText("Transform failed (" + result + "). The previous mesh remains active.");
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
