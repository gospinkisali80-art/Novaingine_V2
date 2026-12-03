package com.novaingine.v2;

import com.google.firebase.auth.FirebaseAuth;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.pm.ActivityInfo;
import android.content.Intent;
import android.net.Uri;
import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.TextView;
import android.widget.ScrollView;
import android.widget.HorizontalScrollView;
import android.widget.Spinner;
import android.widget.ArrayAdapter;
import android.widget.CheckBox;
import android.widget.SeekBar;

public final class MainActivity extends Activity
        implements EditorToolbar.ViewportActions {

    private FrameLayout rootLayout;

    private EngineSurface engineSurface;
    private ViewportInput viewportInput;
    private EditorToolbar editorToolbar;
    private CameraControls cameraControls;

    private TextView statisticsText;
    private LinearLayout editorPanels;
    private TextView playStopButton;
    private boolean playMode;

    private boolean viewportMaximized;
    private View toolsScrim;
    private LinearLayout toolsDrawer;
    private boolean toolsDrawerOpen;
    private boolean drawerPhysicsEnabled;
    private boolean drawerWorldSpace = true;
    private boolean drawerSnapEnabled = true;
    private float drawerGridSnap = 10.0f;
    private float drawerRotationSnap = 10.0f;
    private float drawerScaleSnap = 0.25f;
    private float drawerCameraSpeed = 3.07f;
    private ManualSculptWorkspace manualSculptWorkspace;
    private View projectStartPage;
    private final Handler projectHandler = new Handler(Looper.getMainLooper());
    private File activeProjectDirectory;
    private File activeProjectScene;
    private final Runnable autoSaveTask = new Runnable() {
        @Override public void run() {
            if (activeProjectScene == null || engineSurface == null) return;
            engineSurface.saveSceneAsync(activeProjectScene.getAbsolutePath(), saved -> {
                if (statisticsText != null) statisticsText.setText(saved
                        ? "NOVAINGINE V2  |  AUTO-SAVED" : "NOVAINGINE V2  |  SAVE RETRY");
            });
            projectHandler.postDelayed(this, 5000L);
        }
    };

    private int normalToolbarHeight;
    private int normalInputHeight;

    @Override
    protected void onCreate(Bundle savedInstanceState) {

        super.onCreate(savedInstanceState);

        getWindow().setFlags(
                WindowManager.LayoutParams.FLAG_FULLSCREEN,
                WindowManager.LayoutParams.FLAG_FULLSCREEN
        );

        getWindow().addFlags(
                WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON
        );

        getWindow().getDecorView().setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
        );

        setRequestedOrientation(
                ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE
        );

        normalToolbarHeight = dp(48);
        normalInputHeight = dp(190);

        createViewport();
        createToolbar();
        createTouchControls();
        createStatistics();
        createEditorPanels();

        setContentView(rootLayout);

        cameraControls = new CameraControls(engineSurface);
        showProjectBrowser();
    }

    private void createViewport() {

        rootLayout = new FrameLayout(this);

        rootLayout.setBackgroundColor(Color.BLACK);

        engineSurface = new EngineSurface(this);

        FrameLayout.LayoutParams viewportParams =
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.MATCH_PARENT
                );

        rootLayout.addView(
                engineSurface,
                viewportParams
        );
    }

    private void createToolbar() {

        editorToolbar = new EditorToolbar(
                this,
                engineSurface,
                this
        );

        FrameLayout.LayoutParams toolbarParams =
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        normalToolbarHeight,
                        Gravity.TOP
                );

        rootLayout.addView(
                editorToolbar,
                toolbarParams
        );
    }

    private void createTouchControls() {

        viewportInput = new ViewportInput(
                this,
                engineSurface
        );

        FrameLayout.LayoutParams inputParams =
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        FrameLayout.LayoutParams.MATCH_PARENT,
                        Gravity.BOTTOM
                );

        rootLayout.addView(
                viewportInput,
                inputParams
        );
    }

    private void createStatistics() {

        statisticsText = new TextView(this);

        statisticsText.setTextColor(Color.WHITE);
        statisticsText.setTextSize(11);
        statisticsText.setPadding(
                dp(8),
                dp(5),
                dp(8),
                dp(5)
        );

        statisticsText.setBackgroundColor(
                0x99000000
        );

        statisticsText.setText(
                "NOVAINGINE V2  |  VIEWPORT"
        );

        FrameLayout.LayoutParams statsParams =
                new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.WRAP_CONTENT,
                        FrameLayout.LayoutParams.WRAP_CONTENT,
                        Gravity.TOP | Gravity.END
                );

        statsParams.setMargins(
                0,
                dp(55),
                dp(8),
                0
        );

        rootLayout.addView(
                statisticsText,
                statsParams
        );
    }


    private void createEditorPanels() {
        editorPanels = new LinearLayout(this);
        editorPanels.setOrientation(LinearLayout.HORIZONTAL);
        editorPanels.setPadding(dp(5), dp(4), dp(5), dp(4));
        editorPanels.setBackgroundColor(0xDD202020);

        TextView outliner = new TextView(this);
        outliner.setText("WORLD OUTLINER");
        outliner.setTextColor(Color.WHITE);
        outliner.setTextSize(10);
        outliner.setGravity(Gravity.CENTER);
        outliner.setPadding(dp(10), dp(8), dp(10), dp(8));
        outliner.setBackgroundColor(0xFF3A3A3A);
        outliner.setOnClickListener(view -> showWorldOutliner());

        TextView details = new TextView(this);
        details.setText("DETAILS");
        details.setTextColor(Color.WHITE);
        details.setTextSize(10);
        details.setGravity(Gravity.CENTER);
        details.setPadding(dp(10), dp(8), dp(10), dp(8));
        details.setBackgroundColor(0xFF3A3A3A);
        details.setOnClickListener(view -> showDetailsInspector());

        TextView undo = new TextView(this);
        undo.setText("UNDO");
        undo.setTextColor(Color.WHITE);
        undo.setTextSize(10);
        undo.setGravity(Gravity.CENTER);
        undo.setPadding(dp(10), dp(8), dp(10), dp(8));
        undo.setBackgroundColor(0xFF3A3A3A);
        undo.setOnClickListener(view -> engineSurface.undoScene());

        TextView redo = new TextView(this);
        redo.setText("REDO");
        redo.setTextColor(Color.WHITE);
        redo.setTextSize(10);
        redo.setGravity(Gravity.CENTER);
        redo.setPadding(dp(10), dp(8), dp(10), dp(8));
        redo.setBackgroundColor(0xFF3A3A3A);
        redo.setOnClickListener(view -> engineSurface.redoScene());

        LinearLayout.LayoutParams itemParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
        );
        itemParams.setMargins(dp(3), 0, dp(3), 0);
        editorPanels.addView(outliner, itemParams);
        editorPanels.addView(details, itemParams);
        editorPanels.addView(undo, itemParams);
        editorPanels.addView(redo, itemParams);

        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP | Gravity.END
        );
        params.setMargins(0, dp(55), dp(8), 0);
        rootLayout.addView(editorPanels, params);
    }


    @Override
    public void onOpenToolsDrawer() {
        if (toolsDrawerOpen) {
            closeToolsDrawer();
        } else {
            openToolsDrawer();
        }
    }

    private void openToolsDrawer() {
        if (toolsDrawerOpen || rootLayout == null) return;
        toolsDrawerOpen = true;

        toolsScrim = new View(this);
        toolsScrim.setBackgroundColor(0x99000000);
        toolsScrim.setAlpha(0.0f);
        toolsScrim.setOnClickListener(view -> closeToolsDrawer());
        rootLayout.addView(toolsScrim, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT
        ));

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(0xFF171A20);

        toolsDrawer = new LinearLayout(this);
        toolsDrawer.setOrientation(LinearLayout.VERTICAL);
        toolsDrawer.setPadding(dp(16), dp(18), dp(16), dp(24));
        toolsDrawer.setBackground(new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                new int[]{0xFF242A33, 0xFF15191F}
        ));
        scroll.addView(toolsDrawer);

        addDrawerHeader("NOVAINGINE TOOLS", "EDITOR CONTROL CENTER");

        addDrawerSection("VIEWPORT CONTROLS");
        addDrawerItem("Camera View", "Perspective, top, bottom, front, back, left or right", this::showDrawerCameraViews);
        addDrawerItem("Rendering Mode", "Lit, unlit, wireframe, normals, roughness and metallic", this::showDrawerRenderModes);
        addDrawerItem("Show / Hide", "Grid, shadows, sky, characters and statistics", this::showDrawerVisibility);
        addDrawerItem("Transform Tool", "Select, move, rotate or scale", this::showDrawerTransformModes);
        addDrawerItem("Coordinate Space: " + (drawerWorldSpace ? "WORLD" : "LOCAL"), "Switch transform orientation", () -> {
            drawerWorldSpace = !drawerWorldSpace;
            engineSurface.setWorldSpace(drawerWorldSpace);
            closeToolsDrawer();
        });
        addDrawerItem("Snapping: " + (drawerSnapEnabled ? "ON" : "OFF"), "Toggle snapping; configure grid, rotation and scale increments", this::showDrawerSnapSettings);
        addDrawerItem("Camera Speed", "Adjust viewport navigation speed", this::showDrawerCameraSpeed);
        addDrawerSection("SCENE");
        addDrawerItem("World Outliner", "Browse and select scene objects", this::showWorldOutliner);
        addDrawerItem("Details Inspector", "Edit position, rotation and scale", this::showDetailsInspector);
        addDrawerItem("Save Scene", "Save the current .nova scene", this::saveCurrentScene);
        addDrawerItem("Load Scene", "Load the saved .nova scene", this::loadCurrentScene);
        addDrawerItem("Undo", "Undo the latest supported scene edit", () -> engineSurface.undoScene());
        addDrawerItem("Redo", "Redo the last undone scene edit", () -> engineSurface.redoScene());

        addDrawerSection("WORLD BUILDING");
        addDrawerItem("Terrain Sculpting", "Sculpt the generated terrain surface", this::showTerrainSculptor);
        addDrawerItem("Manual Sculpting", "Open the landscape sculpt editor with brush browser, scene tools and viewport controls", this::showMeshSculptor);
        addDrawerItem("Foliage Painting", "Paint trees and bushes into the scene", this::showFoliagePainter);
        addDrawerItem("Import Meshy3D Model (.glb)", "Bring a Meshy3D export into this project with its mesh, rig, morph targets and animation data", this::openGlbPicker);
        addDrawerItem("Meshy3D Asset Library", "Inspect imported models, bone hierarchies, morph targets and animation clips", this::showMeshyAssetLibrary);

        addDrawerSection("RENDERING");
        addDrawerItem("Global Illumination", "Indirect lighting controls", () -> showToolStatus("Global Illumination"));
        addDrawerItem("Reflections", "Environment and surface reflections", () -> showToolStatus("Reflections"));

        addDrawerSection("GAME SYSTEMS");
        addDrawerItem("Animation", "Play, pause and scrub animation clips imported with Meshy3D models", () -> showGLBAnimationList(-1));
        addDrawerItem("Audio", "Sound sources and audio controls", () -> showToolStatus("Audio"));
        addDrawerItem("AI Assistant", "Groq-hosted Qwen cloud scene-building assistant", this::openAIAssistant);
        addDrawerItem("Visual Scripting", "Create, connect, edit and run gameplay nodes", this::showVisualScriptingEditor);

        addDrawerSection("PROJECT");
        addDrawerItem("Project Home", "Save and return to the project browser", this::returnToProjectBrowser);

        addDrawerSection("ACCOUNT");
        addDrawerItem("Sign Out", "Sign out of your Novaingine account", () -> {
            closeToolsDrawer();
            FirebaseAuth.getInstance().signOut();
            Intent login = new Intent(this, AuthActivity.class);
            login.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
            startActivity(login);
            finish();
        });

        addDrawerSection("EDITOR");
        addDrawerItem("Physics: " + (drawerPhysicsEnabled ? "ON" : "OFF"), "Toggle collision and gravity", () -> {
            drawerPhysicsEnabled = !drawerPhysicsEnabled;
            engineSurface.setPhysicsEnabled(drawerPhysicsEnabled);
            closeToolsDrawer();
        });
        addDrawerItem("Reset Scene", "Restore the default arena", () -> {
            engineSurface.resetScene();
            closeToolsDrawer();
        });
        addDrawerItem("Close Menu", "Return to the viewport", this::closeToolsDrawer);

        FrameLayout.LayoutParams drawerParams = new FrameLayout.LayoutParams(
                Math.min(dp(340), (int)(getResources().getDisplayMetrics().widthPixels * 0.86f)),
                FrameLayout.LayoutParams.MATCH_PARENT,
                Gravity.END
        );
        rootLayout.addView(scroll, drawerParams);
        scroll.setTranslationX(drawerParams.width);
        toolsDrawer = (LinearLayout) scroll.getChildAt(0);

        toolsScrim.animate().alpha(1.0f).setDuration(180).start();
        scroll.animate().translationX(0).setDuration(220).start();
    }

    private void closeToolsDrawer() {
        if (!toolsDrawerOpen) return;
        toolsDrawerOpen = false;
        View drawer = toolsDrawer == null ? null : (View) toolsDrawer.getParent();
        if (drawer == null) {
            if (toolsScrim != null) rootLayout.removeView(toolsScrim);
            toolsScrim = null;
            toolsDrawer = null;
            return;
        }
        final View panel = drawer;
        panel.animate().translationX(panel.getWidth()).setDuration(180)
                .withEndAction(() -> rootLayout.removeView(panel)).start();
        if (toolsScrim != null) {
            View scrim = toolsScrim;
            scrim.animate().alpha(0.0f).setDuration(160)
                    .withEndAction(() -> rootLayout.removeView(scrim)).start();
        }
        toolsScrim = null;
        toolsDrawer = null;
    }

    private void addDrawerHeader(String title, String subtitle) {
        TextView heading = new TextView(this);
        heading.setText(title);
        heading.setTextColor(0xFFFFA52B);
        heading.setTextSize(18);
        heading.setTypeface(android.graphics.Typeface.DEFAULT, android.graphics.Typeface.BOLD);
        heading.setPadding(0, 0, 0, dp(4));
        toolsDrawer.addView(heading);

        TextView sub = new TextView(this);
        sub.setText(subtitle);
        sub.setTextColor(0xFF9BA7B5);
        sub.setTextSize(10);
        sub.setPadding(0, 0, 0, dp(16));
        toolsDrawer.addView(sub);
    }

    private void addDrawerSection(String name) {
        TextView section = new TextView(this);
        section.setText(name);
        section.setTextColor(0xFFFFB45C);
        section.setTextSize(10);
        section.setTypeface(android.graphics.Typeface.DEFAULT, android.graphics.Typeface.BOLD);
        section.setPadding(0, dp(15), 0, dp(6));
        toolsDrawer.addView(section);
    }

    private void addDrawerItem(String title, String subtitle, Runnable action) {
        LinearLayout item = new LinearLayout(this);
        item.setOrientation(LinearLayout.VERTICAL);
        item.setPadding(dp(11), dp(9), dp(11), dp(9));
        GradientDrawable background = new GradientDrawable();
        background.setColor(0xFF303844);
        background.setCornerRadius(dp(7));
        item.setBackground(background);

        TextView name = new TextView(this);
        name.setText(title);
        name.setTextColor(Color.WHITE);
        name.setTextSize(13);
        name.setTypeface(android.graphics.Typeface.DEFAULT, android.graphics.Typeface.BOLD);
        item.addView(name);

        TextView description = new TextView(this);
        description.setText(subtitle);
        description.setTextColor(0xFFB3BDC9);
        description.setTextSize(10);
        item.addView(description);

        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT
        );
        params.setMargins(0, dp(3), 0, dp(3));
        toolsDrawer.addView(item, params);
        item.setOnClickListener(view -> action.run());
    }


    private void showDrawerCameraViews() {
        final String[] names = {"Perspective", "Top", "Bottom", "Left", "Right", "Front", "Back"};
        new android.app.AlertDialog.Builder(this)
                .setTitle("Camera View")
                .setItems(names, (dialog, which) -> {
                    engineSurface.setCameraView(which);
                    closeToolsDrawer();
                }).setNegativeButton("Cancel", null).show();
    }

    private void showDrawerRenderModes() {
        final String[] names = {"Lit", "Unlit", "Wireframe", "Detail Lighting",
                "Lighting Only", "Normals", "Roughness", "Metallic"};
        new android.app.AlertDialog.Builder(this)
                .setTitle("Rendering Mode")
                .setItems(names, (dialog, which) -> {
                    engineSurface.setViewMode(which);
                    closeToolsDrawer();
                }).setNegativeButton("Cancel", null).show();
    }

    private void showDrawerVisibility() {
        final String[] names = {"Sculpt", "Show All", "Hide Grid", "Hide Shadows",
                "Hide Sky", "Hide Characters", "Show Statistics"};
        final int[] flags = {63, 62, 61, 59, 55, 16};
        new android.app.AlertDialog.Builder(this)
                .setTitle("Show / Hide")
                .setItems(names, (dialog, which) -> {
                    if (which == 0) {
                        // Route every editor Sculpt entry point to the current
                        // ManualSculptWorkspace. The legacy nativeEnterSculptMode()
                        // clears the scene and bypasses the brush touch workspace.
                        closeToolsDrawer();
                        openManualSculpting();
                        return;
                    }
                    engineSurface.setShowFlags(flags[which - 1]);
                    closeToolsDrawer();
                }).setNegativeButton("Cancel", null).show();
    }

    private void showDrawerTransformModes() {
        final String[] names = {"Select", "Move", "Rotate", "Scale"};
        new android.app.AlertDialog.Builder(this)
                .setTitle("Transform Tool")
                .setItems(names, (dialog, which) -> {
                    engineSurface.setTransformMode(which);
                    closeToolsDrawer();
                }).setNegativeButton("Cancel", null).show();
    }

    private void showDrawerSnapSettings() {
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(18), dp(8), dp(18), dp(4));
        CheckBox enabled = new CheckBox(this);
        enabled.setText("Enable snapping");
        enabled.setChecked(drawerSnapEnabled);
        content.addView(enabled);
        final String[] gridNames = {"1", "5", "10", "25", "50", "100"};
        final float[] gridValues = {1, 5, 10, 25, 50, 100};
        final String[] rotationNames = {"1°", "5°", "10°", "15°", "30°", "45°", "90°"};
        final float[] rotationValues = {1, 5, 10, 15, 30, 45, 90};
        final String[] scaleNames = {"0.1", "0.25", "0.5", "1.0"};
        final float[] scaleValues = {0.1f, 0.25f, 0.5f, 1.0f};
        Spinner grid = new Spinner(this);
        grid.setAdapter(new ArrayAdapter<String>(this, android.R.layout.simple_spinner_dropdown_item, gridNames));
        grid.setSelection(indexOfFloat(gridValues, drawerGridSnap));
        content.addView(drawerLabel("Grid increment"));
        content.addView(grid);
        Spinner rotation = new Spinner(this);
        rotation.setAdapter(new ArrayAdapter<String>(this, android.R.layout.simple_spinner_dropdown_item, rotationNames));
        rotation.setSelection(indexOfFloat(rotationValues, drawerRotationSnap));
        content.addView(drawerLabel("Rotation increment"));
        content.addView(rotation);
        Spinner scale = new Spinner(this);
        scale.setAdapter(new ArrayAdapter<String>(this, android.R.layout.simple_spinner_dropdown_item, scaleNames));
        scale.setSelection(indexOfFloat(scaleValues, drawerScaleSnap));
        content.addView(drawerLabel("Scale increment"));
        content.addView(scale);
        new android.app.AlertDialog.Builder(this)
                .setTitle("Snapping Settings")
                .setView(content)
                .setPositiveButton("Apply", (dialog, which) -> {
                    drawerSnapEnabled = enabled.isChecked();
                    drawerGridSnap = gridValues[grid.getSelectedItemPosition()];
                    drawerRotationSnap = rotationValues[rotation.getSelectedItemPosition()];
                    drawerScaleSnap = scaleValues[scale.getSelectedItemPosition()];
                    engineSurface.setSnap(drawerSnapEnabled, drawerGridSnap,
                            drawerRotationSnap, drawerScaleSnap);
                    closeToolsDrawer();
                }).setNegativeButton("Cancel", null).show();
    }

    private int indexOfFloat(float[] values, float target) {
        for (int i = 0; i < values.length; i++) if (Math.abs(values[i] - target) < 0.001f) return i;
        return 0;
    }

    private TextView drawerLabel(String value) {
        TextView label = new TextView(this);
        label.setText(value);
        label.setTextColor(Color.WHITE);
        label.setTextSize(12);
        label.setPadding(0, dp(8), 0, dp(2));
        return label;
    }

    private void showDrawerCameraSpeed() {
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(20), dp(12), dp(20), dp(8));
        TextView value = drawerLabel(String.format(java.util.Locale.US, "Speed: %.1f", drawerCameraSpeed));
        content.addView(value);
        android.widget.SeekBar speed = new android.widget.SeekBar(this);
        speed.setMax(100);
        speed.setProgress(Math.max(0, Math.min(100, Math.round((drawerCameraSpeed - 0.1f) / 9.9f * 100))));
        content.addView(speed);
        speed.setOnSeekBarChangeListener(new android.widget.SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(android.widget.SeekBar bar, int progress, boolean fromUser) {
                drawerCameraSpeed = 0.1f + (progress / 100.0f) * 9.9f;
                value.setText(String.format(java.util.Locale.US, "Speed: %.1f", drawerCameraSpeed));
                if (fromUser) engineSurface.setCameraSpeed(drawerCameraSpeed);
            }
            @Override public void onStartTrackingTouch(android.widget.SeekBar bar) {}
            @Override public void onStopTrackingTouch(android.widget.SeekBar bar) {}
        });
        new android.app.AlertDialog.Builder(this)
                .setTitle("Camera Speed")
                .setView(content)
                .setPositiveButton("Done", (dialog, which) -> closeToolsDrawer())
                .show();
    }

    private static final int REQUEST_IMPORT_GLB = 7412;

    public void openSculptAssetPicker() {
        openGlbPicker();
    }

    private void openGlbPicker() {
        closeToolsDrawer();
        if (activeProjectDirectory == null || activeProjectScene == null) {
            android.widget.Toast.makeText(this,
                    "Open or create a Nova project before importing a Meshy3D model.",
                    android.widget.Toast.LENGTH_LONG).show();
            return;
        }
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_MIME_TYPES,
                new String[]{"model/gltf-binary", "application/octet-stream"});
        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, false);
        startActivityForResult(intent, REQUEST_IMPORT_GLB);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQUEST_IMPORT_GLB || resultCode != RESULT_OK
                || data == null || data.getData() == null) return;
        importMeshy3DModel(data.getData());
    }

    private String displayNameForUri(Uri uri) {
        android.database.Cursor cursor = null;
        try {
            cursor = getContentResolver().query(uri,
                    new String[]{android.provider.OpenableColumns.DISPLAY_NAME},
                    null, null, null);
            if (cursor != null && cursor.moveToFirst()) {
                int column = cursor.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
                if (column >= 0) {
                    String value = cursor.getString(column);
                    if (value != null && !value.trim().isEmpty()) return value.trim();
                }
            }
        } catch (Exception ignored) {
        } finally {
            if (cursor != null) cursor.close();
        }
        return "Meshy3D_Model.glb";
    }

    private String safeGlbFileName(String displayName) {
        String safe = displayName == null ? "Meshy3D_Model.glb"
                : displayName.replaceAll("[^A-Za-z0-9._-]", "_");
        if (safe.isEmpty() || safe.equals(".") || safe.equals("..")) safe = "Meshy3D_Model.glb";
        if (!safe.toLowerCase(java.util.Locale.ROOT).endsWith(".glb")) safe += ".glb";
        return safe;
    }

    private void importMeshy3DModel(Uri sourceUri) {
        if (activeProjectDirectory == null || activeProjectScene == null) {
            android.widget.Toast.makeText(this,
                    "Open or create a Nova project before importing a Meshy3D model.",
                    android.widget.Toast.LENGTH_LONG).show();
            return;
        }

        final File projectDirectory = activeProjectDirectory;
        final File sceneFile = activeProjectScene;
        final String selectedName = safeGlbFileName(displayNameForUri(sourceUri));

        new Thread(() -> {
            File assetDirectory = new File(projectDirectory, "Assets/Meshy3D");
            File modelFile = new File(assetDirectory, selectedName);
            if (modelFile.exists()) {
                String baseName = selectedName.substring(0, selectedName.length() - 4);
                modelFile = new File(assetDirectory,
                        baseName + "_" + System.currentTimeMillis() + ".glb");
            }

            try {
                if (!assetDirectory.exists() && !assetDirectory.mkdirs()) {
                    throw new IllegalStateException("Could not create the project's Meshy3D Assets folder.");
                }

                try (InputStream input = getContentResolver().openInputStream(sourceUri);
                     FileOutputStream output = new FileOutputStream(modelFile)) {
                    if (input == null) throw new IllegalStateException("Could not read the selected model.");
                    byte[] buffer = new byte[8192];
                    long total = 0;
                    int read;
                    while ((read = input.read(buffer)) != -1) {
                        total += read;
                        if (total > 100L * 1024L * 1024L) {
                            throw new IllegalArgumentException("Model is larger than 100 MB.");
                        }
                        output.write(buffer, 0, read);
                    }
                }

                try (java.io.FileInputStream verify = new java.io.FileInputStream(modelFile)) {
                    byte[] header = new byte[4];
                    if (verify.read(header) != 4 || header[0] != 'g'
                            || header[1] != 'l' || header[2] != 'T' || header[3] != 'F') {
                        throw new IllegalArgumentException("This file is not a binary glTF (.glb) model.");
                    }
                }

                final File importedFile = modelFile;
                runOnUiThread(() -> {
                    android.widget.Toast.makeText(this,
                            "Importing Meshy3D model: " + importedFile.getName(),
                            android.widget.Toast.LENGTH_SHORT).show();
                    engineSurface.importGlb(importedFile.getAbsolutePath(), count -> {
                        if (count <= 0) {
                            importedFile.delete();
                            android.widget.Toast.makeText(this,
                                    "No supported mesh parts were found in that GLB file.",
                                    android.widget.Toast.LENGTH_LONG).show();
                            return;
                        }
                        engineSurface.saveSceneAsync(sceneFile.getAbsolutePath(), saved -> {
                            String result = "Imported " + count + " mesh part(s) from Meshy3D.";
                            result += saved ? " Nova project saved." : " Scene save failed; the source GLB remains in project Assets/Meshy3D.";
                            android.widget.Toast.makeText(this, result, android.widget.Toast.LENGTH_LONG).show();
                        });
                    });
                });
            } catch (Exception error) {
                modelFile.delete();
                runOnUiThread(() -> android.widget.Toast.makeText(this,
                        "Meshy3D import error: " + error.getMessage(),
                        android.widget.Toast.LENGTH_LONG).show());
            }
        }, "Nova-Meshy3D-Import").start();
    }

    private int glbInt(String[] fields, int index, int fallback) {
        if (fields == null || index < 0 || index >= fields.length) return fallback;
        try { return Integer.parseInt(fields[index]); }
        catch (Exception ignored) { return fallback; }
    }

    private float glbFloat(String[] fields, int index, float fallback) {
        if (fields == null || index < 0 || index >= fields.length) return fallback;
        try {
            float value = Float.parseFloat(fields[index]);
            return Float.isFinite(value) ? value : fallback;
        } catch (Exception ignored) { return fallback; }
    }

    private void showMeshyAssetLibrary() {
        closeToolsDrawer();
        engineSurface.getGLBAssets(assets -> {
            if (assets == null || assets.length == 0) {
                new AlertDialog.Builder(this)
                        .setTitle("MESHY3D ASSET LIBRARY")
                        .setMessage("No Meshy3D or GLB models have been imported into this project yet. Import a .glb export to bring its mesh parts, skeleton, morph targets and animation clips into Novaingine.")
                        .setPositiveButton("IMPORT MODEL", (d, w) -> openGlbPicker())
                        .setNegativeButton("CLOSE", null)
                        .show();
                return;
            }

            String[] labels = new String[assets.length];
            for (int i = 0; i < assets.length; i++) {
                String[] fields = assets[i].split("\\|", -1);
                String name = fields.length > 1 ? fields[1] : "Imported Model " + (i + 1);
                int nodes = glbInt(fields, 2, 0);
                int meshes = glbInt(fields, 3, 0);
                int clips = glbInt(fields, 4, 0);
                labels[i] = name + "  •  " + meshes + " mesh parts  •  "
                        + nodes + " nodes  •  " + clips + " clips";
            }

            new AlertDialog.Builder(this)
                    .setTitle("MESHY3D ASSET LIBRARY")
                    .setItems(labels, (dialog, which) -> showMeshyAssetDetails(assets[which]))
                    .setNeutralButton("IMPORT MODEL", (dialog, which) -> openGlbPicker())
                    .setNegativeButton("CLOSE", null)
                    .show();
        });
    }

    private void showMeshyAssetDetails(String assetRow) {
        String[] fields = assetRow == null ? new String[0] : assetRow.split("\\|", -1);
        int assetIndex = glbInt(fields, 0, -1);
        if (assetIndex < 0) return;
        String assetName = fields.length > 1 ? fields[1] : "Imported Meshy3D Model";
        int nodes = glbInt(fields, 2, 0);
        int meshes = glbInt(fields, 3, 0);
        int clips = glbInt(fields, 4, 0);

        new AlertDialog.Builder(this)
                .setTitle(assetName)
                .setMessage("Mesh parts: " + meshes + "\nScene nodes: " + nodes
                        + "\nAnimation clips: " + clips
                        + "\n\nThe imported GLB keeps supported node transforms, skin weights, inverse-bind data, morph targets and animation tracks.")
                .setItems(new String[]{"BONE / NODE HIERARCHY", "MORPH TARGETS", "ANIMATION CLIPS"},
                        (dialog, which) -> {
                            if (which == 0) showMeshySkeleton(assetIndex, assetName);
                            else if (which == 1) showMeshyMorphTargets(assetIndex, meshes, assetName);
                            else showGLBAnimationList(assetIndex);
                        })
                .setPositiveButton("DONE", null)
                .show();
    }

    private void showMeshySkeleton(int assetIndex, String assetName) {
        engineSurface.getGLBSkeleton(assetIndex, rows -> {
            if (rows == null || rows.length == 0) {
                new AlertDialog.Builder(this).setTitle(assetName + " HIERARCHY")
                        .setMessage("This model has no node or bone hierarchy.")
                        .setPositiveButton("OK", null).show();
                return;
            }

            java.util.HashMap<Integer, Integer> parents = new java.util.HashMap<>();
            java.util.HashMap<Integer, String> names = new java.util.HashMap<>();
            java.util.HashSet<Integer> joints = new java.util.HashSet<>();
            java.util.ArrayList<Integer> order = new java.util.ArrayList<>();
            for (String row : rows) {
                String[] item = row.split("\\|", 4);
                int index = glbInt(item, 0, -1);
                if (index < 0) continue;
                parents.put(index, glbInt(item, 1, -1));
                names.put(index, item.length > 3 ? item[3] : ("Node " + index));
                if (glbInt(item, 2, 0) == 1) joints.add(index);
                order.add(index);
            }

            StringBuilder text = new StringBuilder();
            for (int index : order) {
                int depth = 0;
                int parent = parents.getOrDefault(index, -1);
                java.util.HashSet<Integer> visited = new java.util.HashSet<>();
                while (parent >= 0 && parents.containsKey(parent) && visited.add(parent)
                        && depth < 32) {
                    depth++;
                    parent = parents.getOrDefault(parent, -1);
                }
                for (int i = 0; i < depth; i++) text.append("    ");
                text.append(joints.contains(index) ? "BONE  " : "NODE  ")
                        .append(names.get(index)).append("\n");
            }

            new AlertDialog.Builder(this)
                    .setTitle(assetName + " HIERARCHY")
                    .setMessage(text.toString())
                    .setPositiveButton("DONE", null)
                    .show();
        });
    }

    private void showMeshyMorphTargets(int assetIndex, int meshCount, String assetName) {
        java.util.ArrayList<String> targets = new java.util.ArrayList<>();
        int bindingCount = Math.max(0, Math.min(meshCount, 256));
        collectMeshyMorphTargets(assetIndex, 0, bindingCount, targets, () -> {
            if (targets.isEmpty()) {
                new AlertDialog.Builder(this).setTitle(assetName + " MORPH TARGETS")
                        .setMessage("No morph targets were included in this model.")
                        .setPositiveButton("OK", null).show();
                return;
            }

            String[] labels = new String[targets.size()];
            for (int i = 0; i < targets.size(); i++) {
                String[] item = targets.get(i).split("\\|", 5);
                String targetName = item.length > 2 ? item[2] : "Morph Target";
                float weight = glbFloat(item, 3, 0.0f);
                labels[i] = "Mesh " + glbInt(item, 0, 0) + "  •  " + targetName
                        + "  (" + String.format(java.util.Locale.US, "%.2f", weight) + ")";
            }

            new AlertDialog.Builder(this)
                    .setTitle(assetName + " MORPH TARGETS")
                    .setItems(labels, (dialog, which) -> showMeshyMorphWeightEditor(assetIndex, targets.get(which)))
                    .setPositiveButton("DONE", null)
                    .show();
        });
    }

    private void collectMeshyMorphTargets(int assetIndex, int bindingIndex, int bindingCount,
                                          java.util.ArrayList<String> output, Runnable done) {
        if (bindingIndex >= bindingCount) {
            done.run();
            return;
        }
        engineSurface.getGLBMorphTargets(assetIndex, bindingIndex, rows -> {
            if (rows != null) {
                for (String row : rows) output.add(bindingIndex + "|" + row);
            }
            collectMeshyMorphTargets(assetIndex, bindingIndex + 1, bindingCount, output, done);
        });
    }

    private void showMeshyMorphWeightEditor(int assetIndex, String targetRow) {
        String[] fields = targetRow.split("\\|", 5);
        int binding = glbInt(fields, 0, -1);
        int target = glbInt(fields, 1, -1);
        String name = fields.length > 2 ? fields[2] : "Morph Target";
        float initial = glbFloat(fields, 3, 0.0f);
        if (binding < 0 || target < 0) return;

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(20), dp(14), dp(20), dp(8));
        TextView valueLabel = new TextView(this);
        valueLabel.setTextColor(Color.WHITE);
        valueLabel.setTextSize(13);
        content.addView(valueLabel);
        SeekBar weight = new SeekBar(this);
        weight.setMax(200);
        weight.setProgress(Math.max(0, Math.min(200, Math.round((initial + 1.0f) * 100.0f))));
        content.addView(weight);
        valueLabel.setText(name + "  •  " + String.format(java.util.Locale.US, "%.2f", initial));
        weight.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                float next = progress / 100.0f - 1.0f;
                valueLabel.setText(name + "  •  " + String.format(java.util.Locale.US, "%.2f", next));
                if (fromUser) engineSurface.setGLBMorphWeight(assetIndex, binding, target, next);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {}
            @Override public void onStopTrackingTouch(SeekBar bar) {}
        });

        new AlertDialog.Builder(this)
                .setTitle("MORPH WEIGHT")
                .setView(content)
                .setPositiveButton("SAVE", (dialog, which) -> saveImportedAssetChanges())
                .setNegativeButton("CLOSE", (dialog, which) -> saveImportedAssetChanges())
                .show();
    }

    private void showGLBAnimationList(int selectedAssetIndex) {
        engineSurface.getGLBAnimations(rows -> {
            java.util.ArrayList<String> clips = new java.util.ArrayList<>();
            for (String row : rows == null ? new String[0] : rows) {
                String[] fields = row.split("\\|", 6);
                if (selectedAssetIndex >= 0 && glbInt(fields, 0, -1) != selectedAssetIndex) continue;
                clips.add(row);
            }

            if (clips.isEmpty()) {
                new AlertDialog.Builder(this)
                        .setTitle("MESHY3D ANIMATION")
                        .setMessage("No imported animation clips were found. Import a Meshy3D GLB that contains animation data to use playback here.")
                        .setPositiveButton("IMPORT MODEL", (dialog, which) -> openGlbPicker())
                        .setNegativeButton("CLOSE", null)
                        .show();
                return;
            }

            String[] labels = new String[clips.size()];
            for (int i = 0; i < clips.size(); i++) {
                String[] fields = clips.get(i).split("\\|", 6);
                String model = fields.length > 2 ? fields[2] : "Model";
                String clip = fields.length > 3 ? fields[3] : "Animation";
                float duration = glbFloat(fields, 4, 0.0f);
                labels[i] = model + "  •  " + clip + "  ("
                        + String.format(java.util.Locale.US, "%.2f s", duration) + ")";
            }

            new AlertDialog.Builder(this)
                    .setTitle("ANIMATION CLIPS")
                    .setItems(labels, (dialog, which) -> showGLBAnimationControls(clips.get(which)))
                    .setNegativeButton("CLOSE", null)
                    .show();
        });
    }

    private void showGLBAnimationControls(String clipRow) {
        String[] fields = clipRow.split("\\|", 6);
        int assetIndex = glbInt(fields, 0, -1);
        int clipIndex = glbInt(fields, 1, -1);
        String assetName = fields.length > 2 ? fields[2] : "Imported Model";
        String clipName = fields.length > 3 ? fields[3] : "Animation";
        float duration = Math.max(0.0f, glbFloat(fields, 4, 0.0f));
        if (assetIndex < 0 || clipIndex < 0) return;

        engineSurface.setGLBAnimation(assetIndex, clipIndex, false);
        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(20), dp(14), dp(20), dp(8));
        TextView info = new TextView(this);
        info.setTextColor(Color.WHITE);
        info.setText(assetName + "\n" + clipName + "\nDuration: "
                + String.format(java.util.Locale.US, "%.2f seconds", duration));
        content.addView(info);
        TextView timeLabel = new TextView(this);
        timeLabel.setTextColor(0xFF9EADBF);
        timeLabel.setText("Position: 0.00 s");
        timeLabel.setPadding(0, dp(10), 0, dp(2));
        content.addView(timeLabel);
        SeekBar timeline = new SeekBar(this);
        timeline.setMax(1000);
        content.addView(timeline);
        timeline.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                float seconds = duration * (progress / 1000.0f);
                timeLabel.setText("Position: "
                        + String.format(java.util.Locale.US, "%.2f s", seconds));
                if (fromUser) engineSurface.setGLBAnimationTime(assetIndex, seconds);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {}
            @Override public void onStopTrackingTouch(SeekBar bar) {}
        });

        AlertDialog dialog = new AlertDialog.Builder(this)
                .setTitle("ANIMATION CONTROL")
                .setView(content)
                .setPositiveButton("PLAY", (d, w) -> {
                    engineSurface.setGLBAnimation(assetIndex, clipIndex, true);
                    saveImportedAssetChanges();
                })
                .setNegativeButton("PAUSE", (d, w) -> {
                    engineSurface.setGLBAnimationPlaying(assetIndex, false);
                    saveImportedAssetChanges();
                })
                .setNeutralButton("CLOSE", (d, w) -> saveImportedAssetChanges())
                .create();
        dialog.show();
    }

    private void saveImportedAssetChanges() {
        if (activeProjectScene == null) return;
        engineSurface.saveSceneAsync(activeProjectScene.getAbsolutePath(), saved -> {
            if (!saved) android.widget.Toast.makeText(this,
                    "Could not save the imported model changes.",
                    android.widget.Toast.LENGTH_LONG).show();
        });
    }

    private void showVisualScriptingEditor() {
        closeToolsDrawer();
        VisualScriptEditorView graph = new VisualScriptEditorView(this);
        LinearLayout content = new LinearLayout(this); content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(8), dp(8), dp(8), dp(8));
        TextView help = new TextView(this); help.setText("Drag nodes to arrange the graph. Add nodes, then tap AUTO CONNECT to wire them in order. Branch connects to the next two nodes (True / False). Edit the selected node before running."); help.setTextColor(0xFF344050); help.setTextSize(11); content.addView(help);
        HorizontalScrollView tools = new HorizontalScrollView(this); tools.setHorizontalScrollBarEnabled(false);
        LinearLayout buttons = new LinearLayout(this); buttons.setOrientation(LinearLayout.HORIZONTAL);
        tools.addView(buttons); content.addView(tools);
        java.util.function.BiConsumer<String, Runnable> addButton = (label, action) -> {
            TextView button = new TextView(this); button.setText(label); button.setTextColor(Color.WHITE); button.setTextSize(10); button.setPadding(dp(10), dp(9), dp(10), dp(9)); button.setBackgroundColor(0xFF354354);
            LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT); p.setMargins(dp(2), dp(4), dp(2), dp(4)); buttons.addView(button, p); button.setOnClickListener(v -> action.run());
        };
        addButton.accept("+ BEGIN", () -> graph.addNode(VisualScriptEditorView.BEGIN_PLAY));
        addButton.accept("+ TICK", () -> graph.addNode(VisualScriptEditorView.TICK));
        addButton.accept("+ MOVE", () -> graph.addNode(VisualScriptEditorView.MOVE));
        addButton.accept("+ ROTATE", () -> graph.addNode(VisualScriptEditorView.ROTATE));
        addButton.accept("+ SCALE", () -> graph.addNode(VisualScriptEditorView.SCALE));
        addButton.accept("+ VISIBILITY", () -> graph.addNode(VisualScriptEditorView.VISIBILITY));
        addButton.accept("+ BRANCH", () -> graph.addNode(VisualScriptEditorView.BRANCH));
        addButton.accept("+ END", () -> graph.addNode(VisualScriptEditorView.END));
        addButton.accept("SAVE JSON", () -> {
            try {
                File file = new File(getFilesDir(), "NovaingineVisualScript.json");
                try (FileOutputStream output = new FileOutputStream(file)) {
                    output.write(graph.toJson().getBytes(java.nio.charset.StandardCharsets.UTF_8));
                }
                android.widget.Toast.makeText(this, "Graph saved: " + file.getAbsolutePath(), android.widget.Toast.LENGTH_LONG).show();
            } catch (Exception error) {
                android.widget.Toast.makeText(this, "Graph save failed: " + error.getMessage(), android.widget.Toast.LENGTH_LONG).show();
            }
        });
        addButton.accept("LOAD JSON", () -> {
            try {
                File file = new File(getFilesDir(), "NovaingineVisualScript.json");
                if (!file.exists()) {
                    android.widget.Toast.makeText(this, "No saved visual graph yet", android.widget.Toast.LENGTH_SHORT).show();
                    return;
                }
                byte[] bytes = new byte[(int)Math.min(file.length(), 256 * 1024)];
                try (java.io.FileInputStream input = new java.io.FileInputStream(file)) {
                    int count = input.read(bytes);
                    String json = new String(bytes, 0, Math.max(0, count), java.nio.charset.StandardCharsets.UTF_8);
                    android.widget.Toast.makeText(this, graph.loadJson(json) ? "Graph loaded" : "Invalid graph JSON", android.widget.Toast.LENGTH_SHORT).show();
                }
            } catch (Exception error) {
                android.widget.Toast.makeText(this, "Graph load failed: " + error.getMessage(), android.widget.Toast.LENGTH_LONG).show();
            }
        });
        HorizontalScrollView graphScroll = new HorizontalScrollView(this);
        graphScroll.setFillViewport(false);
        ScrollView vertical = new ScrollView(this);
        vertical.addView(graph, new ScrollView.LayoutParams(dp(760), dp(570)));
        graphScroll.addView(vertical);
        LinearLayout.LayoutParams graphParams = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, dp(570));
        content.addView(graphScroll, graphParams);
        LinearLayout actions = new LinearLayout(this); actions.setOrientation(LinearLayout.HORIZONTAL);
        TextView connect = new TextView(this); connect.setText("AUTO CONNECT"); connect.setTextColor(Color.WHITE); connect.setPadding(dp(10), dp(10), dp(10), dp(10)); connect.setBackgroundColor(0xFF3A725F);
        TextView edit = new TextView(this); edit.setText("EDIT SELECTED"); edit.setTextColor(Color.WHITE); edit.setPadding(dp(10), dp(10), dp(10), dp(10)); edit.setBackgroundColor(0xFF405A79);
        TextView run = new TextView(this); run.setText("▶ RUN GRAPH"); run.setTextColor(Color.WHITE); run.setPadding(dp(10), dp(10), dp(10), dp(10)); run.setBackgroundColor(0xFFB66C21);
        TextView stop = new TextView(this); stop.setText("STOP"); stop.setTextColor(Color.WHITE); stop.setPadding(dp(10), dp(10), dp(10), dp(10)); stop.setBackgroundColor(0xFF8A3C3C);
        actions.addView(connect); actions.addView(edit); actions.addView(run); actions.addView(stop); content.addView(actions);
        connect.setOnClickListener(v -> graph.autoConnect());
        edit.setOnClickListener(v -> editVisualNode(graph));
        run.setOnClickListener(v -> engineSurface.setVisualScript(graph.buildNodeData(), graph.buildNodeValues(), true, ok -> android.widget.Toast.makeText(this, ok ? "Visual graph sent to engine. Begin Play runs once; Tick runs every frame." : "Graph could not be compiled. Check node links and node count.", android.widget.Toast.LENGTH_LONG).show()));
        stop.setOnClickListener(v -> engineSurface.setVisualScript(null, null, false, ok -> android.widget.Toast.makeText(this, "Visual script stopped.", android.widget.Toast.LENGTH_SHORT).show()));
        new AlertDialog.Builder(this).setTitle("NOVA BLUEPRINT GRAPH").setView(content).setNegativeButton("Close", null).show();
    }

    private void editVisualNode(VisualScriptEditorView graph) {
        VisualScriptEditorView.Node node = graph.getSelectedNode();
        if (node == null) return;
        LinearLayout form = new LinearLayout(this); form.setOrientation(LinearLayout.VERTICAL); form.setPadding(dp(16), dp(8), dp(16), dp(4));
        String[] labels = {"Target object ID (0 = selected)", "Vector X", "Vector Y", "Vector Z", "Branch value", "Branch compare value", "Condition: 1 = true, 0 = false"};
        String[] defaults = {String.valueOf(node.objectId), String.valueOf(node.vx), String.valueOf(node.vy), String.valueOf(node.vz), String.valueOf(node.value), String.valueOf(node.compareValue), node.condition ? "1" : "0"};
        EditText[] fields = new EditText[7];
        for (int i = 0; i < labels.length; i++) { TextView label = new TextView(this); label.setText(labels[i]); label.setTextColor(Color.DKGRAY); form.addView(label); EditText field = new EditText(this); field.setSingleLine(true); field.setText(defaults[i]); field.setInputType(android.text.InputType.TYPE_CLASS_NUMBER | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL | android.text.InputType.TYPE_NUMBER_FLAG_SIGNED); form.addView(field); fields[i] = field; }
        new AlertDialog.Builder(this).setTitle("Edit Node " + node.id).setView(form).setPositiveButton("Apply", (d, w) -> {
            try { node.objectId = Math.max(0, Integer.parseInt(fields[0].getText().toString())); } catch (Exception ignored) {}
            try { node.vx = Float.parseFloat(fields[1].getText().toString()); } catch (Exception ignored) {}
            try { node.vy = Float.parseFloat(fields[2].getText().toString()); } catch (Exception ignored) {}
            try { node.vz = Float.parseFloat(fields[3].getText().toString()); } catch (Exception ignored) {}
            try { node.value = Float.parseFloat(fields[4].getText().toString()); } catch (Exception ignored) {}
            try { node.compareValue = Float.parseFloat(fields[5].getText().toString()); } catch (Exception ignored) {}
            try { node.condition = Float.parseFloat(fields[6].getText().toString()) >= 0.5f; } catch (Exception ignored) {}
            graph.invalidate();
        }).setNegativeButton("Cancel", null).show();
    }
    private void showMeshSculptor() {
        closeToolsDrawer();
        openManualSculpting();
    }

    private void openManualSculpting() {
        if (manualSculptWorkspace != null) return;
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
        if (editorToolbar != null) editorToolbar.setVisibility(View.GONE);
        if (viewportInput != null) viewportInput.setVisibility(View.GONE);
        if (statisticsText != null) statisticsText.setVisibility(View.GONE);
        if (editorPanels != null) editorPanels.setVisibility(View.GONE);

        engineSurface.setManualSculptWorkspace(true);
        manualSculptWorkspace = new ManualSculptWorkspace(
                this, engineSurface, this::closeManualSculpting);
        rootLayout.addView(manualSculptWorkspace, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));
    }

    private void closeManualSculpting() {
        if (manualSculptWorkspace == null) return;
        rootLayout.removeView(manualSculptWorkspace);
        manualSculptWorkspace = null;
        engineSurface.setSculptOptions(false, 0, 0.18f, 0.12f, 0.5f, 0, false, 1.0f, 0.25f, 0.0f, false, 1);
        engineSurface.setManualSculptWorkspace(false);
        if (editorToolbar != null) editorToolbar.setVisibility(View.VISIBLE);
        if (viewportInput != null) viewportInput.setVisibility(View.VISIBLE);
        if (statisticsText != null) statisticsText.setVisibility(View.VISIBLE);
        if (editorPanels != null) editorPanels.setVisibility(View.VISIBLE);
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_LANDSCAPE);
    }

    @Override
    public void onBackPressed() {
        if (manualSculptWorkspace != null) {
            closeManualSculpting();
            return;
        }
        super.onBackPressed();
    }

    private void showFoliagePainter() {
        closeToolsDrawer();

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(18), dp(8), dp(18), dp(4));

        TextView info = new TextView(this);
        info.setText("Paint a bounded group of low-poly trees or bushes around a world X/Z position. Each tree uses a trunk and canopy. Foliage is part of the scene and supports Undo.");
        info.setTextColor(Color.DKGRAY);
        info.setTextSize(12);
        content.addView(info);

        String[] labels = {"Brush center X", "Brush center Z", "Brush radius", "Plant count"};
        String[] defaults = {"0", "-4", "8", "18"};
        EditText[] fields = new EditText[4];
        for (int i = 0; i < fields.length; i++) {
            TextView label = new TextView(this);
            label.setText(labels[i]);
            label.setTextColor(Color.DKGRAY);
            label.setTextSize(11);
            content.addView(label);

            EditText field = new EditText(this);
            field.setSingleLine(true);
            field.setInputType(android.text.InputType.TYPE_CLASS_NUMBER
                    | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL
                    | android.text.InputType.TYPE_NUMBER_FLAG_SIGNED);
            field.setText(defaults[i]);
            content.addView(field);
            fields[i] = field;
        }

        new AlertDialog.Builder(this)
                .setTitle("Foliage Painter")
                .setView(content)
                .setPositiveButton("Paint Trees", (dialog, which) ->
                        applyFoliageBrush(fields, 0))
                .setNeutralButton("Paint Bushes", (dialog, which) ->
                        applyFoliageBrush(fields, 1))
                .setNegativeButton("Clear Foliage", (dialog, which) -> {
                    int removed = engineSurface.clearFoliage();
                    android.widget.Toast.makeText(this,
                            removed > 0 ? "Removed " + removed + " foliage objects" : "No foliage to clear",
                            android.widget.Toast.LENGTH_SHORT).show();
                })
                .show();
    }

    private float foliageValue(EditText field, float fallback) {
        try {
            return Float.parseFloat(field.getText().toString().trim());
        } catch (Exception ignored) {
            return fallback;
        }
    }

    private void applyFoliageBrush(EditText[] fields, int kind) {
        float x = foliageValue(fields[0], 0.0f);
        float z = foliageValue(fields[1], -4.0f);
        float radius = foliageValue(fields[2], 8.0f);
        int count = Math.round(foliageValue(fields[3], 18.0f));
        int planted = engineSurface.paintFoliage(x, z, radius, count, kind);
        android.widget.Toast.makeText(this,
                planted > 0 ? "Painted " + planted + (kind == 0 ? " trees" : " bushes")
                        : "No foliage placed (mobile scene limit reached)",
                android.widget.Toast.LENGTH_SHORT).show();
    }

    private void showTerrainSculptor() {
        closeToolsDrawer();

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(18), dp(8), dp(18), dp(4));

        TextView info = new TextView(this);
        info.setText("Create an editable 11 x 11 terrain patch, then sculpt around a world X/Z position. The patch is centered near the arena.");
        info.setTextColor(Color.DKGRAY);
        info.setTextSize(12);
        content.addView(info);

        String[] labels = {"Brush center X", "Brush center Z", "Brush radius", "Brush strength"};
        EditText[] fields = new EditText[4];
        String[] defaults = {"0", "-4", "3.0", "0.45"};
        for (int i = 0; i < fields.length; i++) {
            TextView label = new TextView(this);
            label.setText(labels[i]);
            label.setTextColor(Color.DKGRAY);
            label.setTextSize(11);
            content.addView(label);

            EditText field = new EditText(this);
            field.setSingleLine(true);
            field.setInputType(android.text.InputType.TYPE_CLASS_NUMBER
                    | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL
                    | android.text.InputType.TYPE_NUMBER_FLAG_SIGNED);
            field.setText(defaults[i]);
            content.addView(field);
            fields[i] = field;
        }

        new AlertDialog.Builder(this)
                .setTitle("Terrain Sculpting")
                .setView(content)
                .setNeutralButton("Generate", (dialog, which) -> {
                    boolean ok = engineSurface.createTerrain();
                    android.widget.Toast.makeText(this,
                            ok ? "Terrain generated" : "Terrain generation failed",
                            android.widget.Toast.LENGTH_SHORT).show();
                })
                .setPositiveButton("Raise", (dialog, which) ->
                        applyTerrainBrush(fields, 0))
                .setNegativeButton("More Tools", (dialog, which) ->
                        showTerrainModes(fields))
                .show();
    }

    private float terrainValue(EditText field, float fallback) {
        try {
            return Float.parseFloat(field.getText().toString().trim());
        } catch (Exception ignored) {
            return fallback;
        }
    }

    private void applyTerrainBrush(EditText[] fields, int mode) {
        float x = terrainValue(fields[0], 0.0f);
        float z = terrainValue(fields[1], -4.0f);
        float radius = terrainValue(fields[2], 3.0f);
        float strength = terrainValue(fields[3], 0.45f);
        boolean changed = engineSurface.sculptTerrain(x, z, radius, strength, mode);
        android.widget.Toast.makeText(this,
                changed ? "Terrain sculpted" : "No terrain found or no change",
                android.widget.Toast.LENGTH_SHORT).show();
    }

    private void showTerrainModes(EditText[] fields) {
        new AlertDialog.Builder(this)
                .setTitle("Terrain Brush")
                .setItems(new String[]{"Lower", "Smooth", "Flatten"},
                        (dialog, which) -> applyTerrainBrush(fields, which + 1))
                .setNegativeButton("Cancel", null)
                .show();
    }

    private void openAIAssistant() {
        closeToolsDrawer();
        new AIEditorAssistant(this, engineSurface).show();
    }

    private void showToolStatus(String toolName) {
        closeToolsDrawer();
        new AlertDialog.Builder(this)
                .setTitle(toolName)
                .setMessage("This system is listed in the Tools drawer, but its engine implementation is not complete yet. It will be added and build-tested in a separate stage.")
                .setPositiveButton("OK", null)
                .show();
    }


    private File projectsDirectory() {
        File dir = new File(getFilesDir(), "NovaProjects");
        if (!dir.exists()) dir.mkdirs();
        return dir;
    }

    private void showProjectBrowser() {
        if (projectStartPage != null) rootLayout.removeView(projectStartPage);
        FrameLayout page = new FrameLayout(this);
        page.setBackgroundColor(0xFF0B111B);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(22), dp(18), dp(22), dp(12));
        panel.setBackground(new GradientDrawable(GradientDrawable.Orientation.TL_BR,
                new int[]{0xFF1B3045, 0xFF0B111B, 0xFF111B27}));
        page.addView(panel, new FrameLayout.LayoutParams(-1, -1));

        TextView logo = new TextView(this);
        logo.setText("N O V A I N G I N E   V 2");
        logo.setTextColor(0xFF72BEFF);
        logo.setTextSize(13);
        logo.setTypeface(android.graphics.Typeface.DEFAULT, android.graphics.Typeface.BOLD);
        panel.addView(logo);

        TextView heading = new TextView(this);
        heading.setText("What are we creating today?");
        heading.setTextColor(Color.WHITE);
        heading.setTextSize(24);
        heading.setTypeface(android.graphics.Typeface.DEFAULT, android.graphics.Typeface.BOLD);
        heading.setPadding(0, dp(7), 0, dp(2));
        panel.addView(heading);

        TextView sub = new TextView(this);
        sub.setText("Start fresh, open a project, or continue building.");
        sub.setTextColor(0xFF9EADBF);
        sub.setTextSize(12);
        panel.addView(sub);

        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        actions.setPadding(0, dp(16), 0, dp(12));
        panel.addView(actions);
        addProjectCard(actions, "＋  NEW PROJECT", "Clean empty level", 0xFF24527A, this::createNewProject);
        addProjectCard(actions, "▣  OPEN PROJECT", "Browse saved projects", 0xFF303E50, this::chooseProject);

        TextView recent = new TextView(this);
        recent.setText("RECENT PROJECTS");
        recent.setTextColor(0xFF75BFFF);
        recent.setTextSize(11);
        recent.setTypeface(android.graphics.Typeface.DEFAULT, android.graphics.Typeface.BOLD);
        recent.setPadding(0, dp(5), 0, dp(7));
        panel.addView(recent);

        ScrollView scroll = new ScrollView(this);
        LinearLayout list = new LinearLayout(this);
        list.setOrientation(LinearLayout.VERTICAL);
        scroll.addView(list);
        panel.addView(scroll, new LinearLayout.LayoutParams(-1, 0, 1f));
        File[] dirs = projectsDirectory().listFiles();
        if (dirs != null) {
            java.util.Arrays.sort(dirs, (a, b) -> Long.compare(b.lastModified(), a.lastModified()));
            for (File dir : dirs) {
                File scene = new File(dir, "Scene.nova");
                if (!dir.isDirectory() || !scene.isFile()) continue;
                LinearLayout row = new LinearLayout(this);
                row.setOrientation(LinearLayout.VERTICAL);
                row.setPadding(dp(10), dp(8), dp(10), dp(8));
                row.setBackgroundColor(0xFF1D2936);
                TextView name = new TextView(this);
                name.setText("▰  " + dir.getName());
                name.setTextColor(Color.WHITE);
                name.setTextSize(13);
                name.setTypeface(android.graphics.Typeface.DEFAULT, android.graphics.Typeface.BOLD);
                row.addView(name);
                TextView date = new TextView(this);
                date.setText("Saved project  ·  " + android.text.format.DateFormat.format("MMM d, HH:mm", dir.lastModified()));
                date.setTextColor(0xFF9EADBF);
                date.setTextSize(10);
                row.addView(date);
                LinearLayout.LayoutParams rp = new LinearLayout.LayoutParams(-1, -2);
                rp.setMargins(0, 0, 0, dp(5));
                list.addView(row, rp);
                row.setOnClickListener(v -> openProject(dir, scene));
            }
        }
        if (list.getChildCount() == 0) {
            TextView empty = new TextView(this);
            empty.setText("No projects yet. Create your first project.");
            empty.setTextColor(0xFF8797AA);
            empty.setTextSize(12);
            empty.setPadding(dp(8), dp(12), dp(8), dp(12));
            list.addView(empty);
        }

        TextView example = new TextView(this);
        example.setText("OPEN ARENA EXAMPLE   →");
        example.setTextColor(0xFFFFC16B);
        example.setTextSize(12);
        example.setPadding(dp(12), dp(11), dp(12), dp(9));
        example.setBackgroundColor(0xFF202A36);
        panel.addView(example);
        example.setOnClickListener(v -> openArenaExample());

        TextView footer = new TextView(this);
        footer.setText("AUTO-SAVE ENABLED  ·  PROJECTS STORED ON THIS DEVICE");
        footer.setTextColor(0xFF8E9EAF);
        footer.setTextSize(9);
        footer.setPadding(0, dp(9), 0, 0);
        panel.addView(footer);
        projectStartPage = page;
        rootLayout.addView(page, new FrameLayout.LayoutParams(-1, -1));
    }

    private void addProjectCard(LinearLayout parent, String title, String detail,
                                int color, Runnable action) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(11), dp(10), dp(11), dp(10));
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(color);
        bg.setCornerRadius(dp(8));
        card.setBackground(bg);
        TextView name = new TextView(this);
        name.setText(title);
        name.setTextColor(Color.WHITE);
        name.setTextSize(12);
        name.setTypeface(android.graphics.Typeface.DEFAULT, android.graphics.Typeface.BOLD);
        card.addView(name);
        TextView detailView = new TextView(this);
        detailView.setText(detail);
        detailView.setTextColor(0xFFD0D9E3);
        detailView.setTextSize(10);
        detailView.setPadding(0, dp(4), 0, 0);
        card.addView(detailView);
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, -2, 1f);
        p.setMargins(0, 0, dp(8), 0);
        parent.addView(card, p);
        card.setOnClickListener(v -> action.run());
    }

    private void createNewProject() {
        EditText input = new EditText(this);
        input.setSingleLine(true);
        input.setHint("My New World");
        new AlertDialog.Builder(this).setTitle("New Project").setMessage("Choose a project name")
                .setView(input).setPositiveButton("CREATE", (d, w) -> {
                    String name = input.getText().toString().trim().replaceAll("[^A-Za-z0-9 _-]", "");
                    if (name.length() > 40) name = name.substring(0, 40).trim();
                    if (name.isEmpty()) name = "Untitled Project";
                    File dir = new File(projectsDirectory(), name);
                    if (dir.exists()) {
                        android.widget.Toast.makeText(this, "That project already exists.", android.widget.Toast.LENGTH_LONG).show();
                        return;
                    }
                    if (!dir.mkdirs()) {
                        android.widget.Toast.makeText(this, "Could not create project folder.", android.widget.Toast.LENGTH_LONG).show();
                        return;
                    }
                    activeProjectDirectory = dir;
                    activeProjectScene = new File(dir, "Scene.nova");
                    final String projectName = name;
                    engineSurface.createEmptyScene(activeProjectScene.getAbsolutePath(), ok -> {
                        if (ok) enterProject("Created " + projectName);
                        else android.widget.Toast.makeText(this, "Could not initialize project.", android.widget.Toast.LENGTH_LONG).show();
                    });
                }).setNegativeButton("CANCEL", null).show();
    }

    private void chooseProject() {
        File[] dirs = projectsDirectory().listFiles();
        java.util.ArrayList<File> valid = new java.util.ArrayList<>();
        if (dirs != null) for (File dir : dirs)
            if (dir.isDirectory() && new File(dir, "Scene.nova").isFile()) valid.add(dir);
        if (valid.isEmpty()) {
            new AlertDialog.Builder(this).setMessage("No saved projects found.").setPositiveButton("OK", null).show();
            return;
        }
        String[] names = new String[valid.size()];
        for (int i = 0; i < valid.size(); i++) names[i] = valid.get(i).getName();
        new AlertDialog.Builder(this).setTitle("Open Project").setItems(names, (d, which) -> {
            File dir = valid.get(which);
            openProject(dir, new File(dir, "Scene.nova"));
        }).setNegativeButton("CANCEL", null).show();
    }

    private void openProject(File dir, File scene) {
        activeProjectDirectory = dir;
        activeProjectScene = scene;
        engineSurface.loadSceneAsync(scene.getAbsolutePath(), ok -> {
            if (ok) enterProject("Opened " + dir.getName());
            else android.widget.Toast.makeText(this, "Project load failed.", android.widget.Toast.LENGTH_LONG).show();
        });
    }

    private void openArenaExample() {
        File dir = new File(projectsDirectory(), "Arena Example");
        if (!dir.exists()) dir.mkdirs();
        activeProjectDirectory = dir;
        activeProjectScene = new File(dir, "Scene.nova");
        engineSurface.resetScene();
        projectHandler.postDelayed(() -> engineSurface.saveSceneAsync(
                activeProjectScene.getAbsolutePath(), ok -> {
                    if (ok) enterProject("Arena example opened");
                    else android.widget.Toast.makeText(this, "Could not save arena example.", android.widget.Toast.LENGTH_LONG).show();
                }), 700L);
    }

    private void enterProject(String message) {
        if (projectStartPage != null) rootLayout.removeView(projectStartPage);
        projectStartPage = null;
        projectHandler.removeCallbacks(autoSaveTask);
        projectHandler.postDelayed(autoSaveTask, 5000L);
        android.widget.Toast.makeText(this, message, android.widget.Toast.LENGTH_SHORT).show();
    }

    private void returnToProjectBrowser() {
        closeToolsDrawer();
        if (activeProjectScene == null) {
            showProjectBrowser();
            return;
        }
        engineSurface.saveSceneAsync(activeProjectScene.getAbsolutePath(), saved -> {
            projectHandler.removeCallbacks(autoSaveTask);
            showProjectBrowser();
        });
    }

    private java.io.File sceneFile() {
        return activeProjectScene != null ? activeProjectScene : new java.io.File(getFilesDir(), "NovaingineScene.nova");
    }

    private void saveCurrentScene() {
        boolean saved = engineSurface.saveScene(sceneFile().getAbsolutePath());
        closeToolsDrawer();
        android.widget.Toast.makeText(this,
                saved ? "Scene saved" : "Scene save failed",
                android.widget.Toast.LENGTH_SHORT).show();
    }

    private void loadCurrentScene() {
        boolean loaded = engineSurface.loadScene(sceneFile().getAbsolutePath());
        closeToolsDrawer();
        android.widget.Toast.makeText(this,
                loaded ? "Scene loaded" : "No saved scene found / load failed",
                android.widget.Toast.LENGTH_SHORT).show();
    }

    private void showWorldOutliner() {
        String[] objects = engineSurface.getSceneObjects();
        if (objects == null || objects.length == 0) {
            new AlertDialog.Builder(this)
                    .setTitle("World Outliner")
                    .setMessage("The scene contains no objects.")
                    .setPositiveButton("Close", null)
                    .show();
            return;
        }

        String[] labels = new String[objects.length];
        int[] ids = new int[objects.length];
        for (int i = 0; i < objects.length; i++) {
            String row = objects[i] == null ? "" : objects[i];
            int split = row.indexOf('|');
            try {
                ids[i] = Integer.parseInt(split < 0 ? row : row.substring(0, split));
            } catch (NumberFormatException ignored) {
                ids[i] = 0;
            }
            labels[i] = split < 0 ? row : row.substring(split + 1);
        }

        new AlertDialog.Builder(this)
                .setTitle("World Outliner  •  " + objects.length + " objects")
                .setItems(labels, (dialog, which) -> {
                    if (ids[which] != 0) {
                        engineSurface.selectObjectById(ids[which]);
                    }
                })
                .setNegativeButton("Close", null)
                .show();
    }

    private void showDetailsInspector() {
        float[] values = engineSurface.getSelectedTransform();
        if (values == null || values.length < 9) return;

        String[] names = {
                "Position X", "Position Y", "Position Z",
                "Rotation X", "Rotation Y", "Rotation Z",
                "Scale X", "Scale Y", "Scale Z"
        };

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(18), dp(8), dp(18), dp(4));

        EditText[] fields = new EditText[9];
        for (int i = 0; i < fields.length; i++) {
            TextView label = new TextView(this);
            label.setText(names[i]);
            label.setTextColor(Color.DKGRAY);
            label.setTextSize(11);
            content.addView(label);

            EditText field = new EditText(this);
            field.setSingleLine(true);
            field.setInputType(android.text.InputType.TYPE_CLASS_NUMBER
                    | android.text.InputType.TYPE_NUMBER_FLAG_DECIMAL
                    | android.text.InputType.TYPE_NUMBER_FLAG_SIGNED);
            field.setText(String.format(java.util.Locale.US, "%.3f", values[i]));
            content.addView(field);
            fields[i] = field;
        }

        new AlertDialog.Builder(this)
                .setTitle("Details Inspector")
                .setView(content)
                .setPositiveButton("Apply", (dialog, which) -> {
                    float[] updated = values.clone();
                    for (int i = 0; i < fields.length; i++) {
                        try {
                            updated[i] = Float.parseFloat(
                                    fields[i].getText().toString().trim()
                            );
                        } catch (NumberFormatException ignored) {
                            updated[i] = values[i];
                        }
                    }
                    engineSurface.setSelectedTransform(updated);
                })
                .setNegativeButton("Cancel", null)
                .show();
    }

    @Override
    public void onTogglePlay() {
        playMode = !playMode;
        if (playMode) {
            closeToolsDrawer();
            engineSurface.setEnginePaused(false);
            engineSurface.setPhysicsEnabled(true);
            editorToolbar.setVisibility(View.GONE);
            if (editorPanels != null) editorPanels.setVisibility(View.GONE);
            statisticsText.setText("PLAY MODE  •  LIVE");
            statisticsText.setVisibility(View.VISIBLE);
            if (playStopButton == null) {
                playStopButton = new TextView(this);
                playStopButton.setText("■  STOP");
                playStopButton.setTextColor(Color.WHITE);
                playStopButton.setTextSize(12);
                playStopButton.setTypeface(null, android.graphics.Typeface.BOLD);
                playStopButton.setGravity(Gravity.CENTER);
                playStopButton.setPadding(dp(14), dp(9), dp(14), dp(9));
                playStopButton.setBackground(new GradientDrawable(
                        GradientDrawable.Orientation.LEFT_RIGHT,
                        new int[]{0xFFE34B4B, 0xFF9E2525}));
                FrameLayout.LayoutParams stopParams = new FrameLayout.LayoutParams(
                        FrameLayout.LayoutParams.WRAP_CONTENT,
                        FrameLayout.LayoutParams.WRAP_CONTENT,
                        Gravity.TOP | Gravity.END);
                stopParams.setMargins(0, dp(8), dp(10), 0);
                rootLayout.addView(playStopButton, stopParams);
                playStopButton.setOnClickListener(v -> onTogglePlay());
            }
            playStopButton.setVisibility(View.VISIBLE);
        } else {
            engineSurface.setEnginePaused(false);
            engineSurface.setPhysicsEnabled(false);
            editorToolbar.setVisibility(View.VISIBLE);
            if (editorPanels != null) editorPanels.setVisibility(View.VISIBLE);
            statisticsText.setText("NOVAINGINE V2  |  VIEWPORT");
            if (playStopButton != null) playStopButton.setVisibility(View.GONE);
        }
    }

    @Override
    public void onToggleMaximize() {

        viewportMaximized = !viewportMaximized;

        if (viewportMaximized) {

            editorToolbar.setVisibility(View.GONE);
            viewportInput.setVisibility(View.GONE);
            statisticsText.setVisibility(View.GONE);

        } else {

            editorToolbar.setVisibility(View.VISIBLE);
            viewportInput.setVisibility(View.VISIBLE);
            statisticsText.setVisibility(View.VISIBLE);
        }
    }

    private int dp(float value) {

        return (int) (
                value * getResources()
                        .getDisplayMetrics()
                        .density + 0.5f
        );
    }

    @Override
    protected void onResume() {

        super.onResume();

        if (engineSurface != null) {
            engineSurface.onResume();
        }
    }

    @Override
    protected void onPause() {

        projectHandler.removeCallbacks(autoSaveTask);
        if (activeProjectScene != null && engineSurface != null) engineSurface.saveScene(activeProjectScene.getAbsolutePath());
        if (engineSurface != null) {
            engineSurface.onPause();
        }

        super.onPause();
    }

    @Override
    protected void onDestroy() {

        projectHandler.removeCallbacks(autoSaveTask);
        cameraControls = null;
        manualSculptWorkspace = null;
        viewportInput = null;
        editorToolbar = null;
        engineSurface = null;
        rootLayout = null;

        super.onDestroy();
    }
}
