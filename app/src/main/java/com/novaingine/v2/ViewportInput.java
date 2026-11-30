package com.novaingine.v2;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;

public final class ViewportInput extends View {

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final EngineSurface engineSurface;

    private float leftCenterX, rightCenterX, centerY;
    private float leftKnobX, leftKnobY, rightKnobX, rightKnobY;
    private float joystickRadius, knobRadius, density;

    private int movePointerId = -1;
    private int lookPointerId = -1;
    private int upPointerId = -1;
    private int downPointerId = -1;

    private boolean moveActive;
    private boolean lookActive;
    private boolean gameplayMode;
    private boolean movingUp;
    private boolean movingDown;
    private boolean viewportTouchActive;
    private boolean showMoveGizmo;
    private long lastSelectionTapTime;
    private float lastSelectionTapX;
    private float lastSelectionTapY;
    private boolean selectionTapCandidate;
    private int selectionPointerId = -1;
    private float selectionDownX, selectionDownY;
    private boolean transformGizmoDragging;
    private int transformGizmoAxis = -1;
    // 0 = Move, 2 = Rotate, 3 = Scale (matches the native transform modes).
    private int transformMode = 0;
    private float transformGizmoLastX, transformGizmoLastY;
    private float[] transformGizmoStart;
    private float[] transformGizmoAxisScreen;
    private float[] transformGizmoPlaneBasis;

    private final RectF upButton = new RectF();
    private final RectF downButton = new RectF();

    public ViewportInput(Context context, EngineSurface engineSurface) {
        super(context);
        this.engineSurface = engineSurface;
        density = getResources().getDisplayMetrics().density;
        // Keep this transparent overlay in the normal hardware-composited layer.
        // A cached software layer can leave stale rectangular artifacts after app resume.
        setLayerType(View.LAYER_TYPE_NONE, null);
        setClickable(true);
    }

    @Override
    protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        super.onSizeChanged(width, height, oldWidth, oldHeight);

        joystickRadius = 55.0f * density;
        knobRadius = 23.0f * density;

        leftCenterX = 85.0f * density;
        rightCenterX = width - 85.0f * density;
        centerY = height - 90.0f * density;

        leftKnobX = leftCenterX;
        leftKnobY = centerY;
        rightKnobX = rightCenterX;
        rightKnobY = centerY;

        float buttonSize = 38.0f * density;
        float right = width - 150.0f * density;
        upButton.set(right - buttonSize, 8.0f * density,
                right, 8.0f * density + buttonSize);
        downButton.set(right - buttonSize, 52.0f * density,
                right, 52.0f * density + buttonSize);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        drawStick(canvas, leftCenterX, leftKnobX, leftKnobY, moveActive, "MOVE");
        drawStick(canvas, rightCenterX, rightKnobX, rightKnobY, lookActive, "LOOK");
        drawVerticalButtons(canvas);
        drawMoveGizmo(canvas);
        if (showMoveGizmo) drawTransformModeBar(canvas);
    }

    private float[] projectedGizmo() {
        if (!showMoveGizmo) return null;
        try {
            float[] points = engineSurface.projectSelectedGizmo();
            if (points == null || points.length < 16) return null;
            for (int i = 0; i < 4; i++) {
                if (!Float.isFinite(points[i * 4]) || !Float.isFinite(points[i * 4 + 1])
                        || points[i * 4 + 3] <= 0.0001f) return null;
            }
            return points;
        } catch (Exception ignored) {
            return null;
        }
    }

    private float screenX(float ndc) { return (ndc + 1.0f) * getWidth() * 0.5f; }
    private float screenY(float ndc) { return (1.0f - ndc) * getHeight() * 0.5f; }

    private void drawMoveGizmo(Canvas canvas) {
        float[] p = projectedGizmo();
        if (p == null) return;
        float ox = screenX(p[0]), oy = screenY(p[1]);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xAA38BDF8);
        canvas.drawRoundRect(ox - 8.0f*density, oy - 8.0f*density,
                ox + 8.0f*density, oy + 8.0f*density, 3.0f*density, 3.0f*density, paint);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(1.5f*density);
        paint.setColor(0xFFEAF6FF);
        canvas.drawRoundRect(ox - 8.0f*density, oy - 8.0f*density,
                ox + 8.0f*density, oy + 8.0f*density, 3.0f*density, 3.0f*density, paint);
        int[] colors = {0xFFFF5555, 0xFF63D879, 0xFF579BFF};
        for (int axis = 0; axis < 3; axis++) {
            int o = (axis + 1) * 4;
            float ex = screenX(p[o]), ey = screenY(p[o + 1]);
            float dx = ex - ox, dy = ey - oy;
            float length = (float) Math.hypot(dx, dy);
            if (length < 5f || length > Math.max(getWidth(), getHeight()) * 0.8f) continue;
            float scale = Math.min(1f, 76f * density / length);
            ex = ox + dx * scale; ey = oy + dy * scale;
            paint.setColor(colors[axis]);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(4f * density);
            paint.setStrokeCap(Paint.Cap.ROUND);
            canvas.drawLine(ox, oy, ex, ey, paint);
            paint.setStyle(Paint.Style.FILL);
            float head = 11.0f * density;
            float ux = dx / length, uy = dy / length;
            float bx = ex - ux * head, by = ey - uy * head;
            Path arrow = new Path();
            arrow.moveTo(ex, ey);
            arrow.lineTo(bx - uy * head * 0.48f, by + ux * head * 0.48f);
            arrow.lineTo(bx + uy * head * 0.48f, by - ux * head * 0.48f);
            arrow.close();
            canvas.drawPath(arrow, paint);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
            paint.setTextSize(10.0f * density);
            canvas.drawText(axis == 0 ? "X" : axis == 1 ? "Y" : "Z",
                    ex + ux * 10.0f * density, ey + uy * 10.0f * density - 2.0f * density, paint);
            paint.setTypeface(android.graphics.Typeface.DEFAULT);
            paint.setTextAlign(Paint.Align.LEFT);
        }
    }

    private RectF transformModeButton(int index) {
        float width = 50.0f * density, height = 28.0f * density, gap = 4.0f * density;
        float right = getWidth() - 12.0f * density;
        float top = 54.0f * density;
        float left = right - (3.0f * width + 2.0f * gap) + index * (width + gap);
        return new RectF(left, top, left + width, top + height);
    }

    private void drawTransformModeBar(Canvas canvas) {
        String[] labels = {"MOVE", "ROT", "SCALE"};
        int[] modes = {0, 2, 3};
        for (int i = 0; i < 3; i++) {
            RectF r = transformModeButton(i);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(transformMode == modes[i] ? 0xFF1676C5 : 0xDD202832);
            canvas.drawRoundRect(r, 7.0f*density, 7.0f*density, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(1.0f*density);
            paint.setColor(transformMode == modes[i] ? 0xFF8DD3FF : 0xFF667482);
            canvas.drawRoundRect(r, 7.0f*density, 7.0f*density, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.WHITE);
            paint.setTextAlign(Paint.Align.CENTER);
            paint.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
            paint.setTextSize(10.0f*density);
            canvas.drawText(labels[i], r.centerX(), r.centerY() + 3.5f*density, paint);
        }
        paint.setTextAlign(Paint.Align.LEFT);
        paint.setTypeface(android.graphics.Typeface.DEFAULT);
    }

    private int hitMoveGizmo(float x, float y) {
        float[] p = projectedGizmo();
        if (p == null) return -1;
        float ox = screenX(p[0]), oy = screenY(p[1]);
        if (Math.hypot(x - ox, y - oy) <= 20.0f * density) {
            transformGizmoAxisScreen = new float[6];
            return 3;
        }
        float best = 18f * density;
        int selected = -1;
        transformGizmoAxisScreen = new float[6];
        for (int axis = 0; axis < 3; axis++) {
            int o = (axis + 1) * 4;
            float ex = screenX(p[o]), ey = screenY(p[o + 1]);
            float dx = ex - ox, dy = ey - oy;
            float length = (float) Math.hypot(dx, dy);
            if (length < 5f || length > Math.max(getWidth(), getHeight()) * 0.8f) continue;
            float scale = Math.min(1f, 76f * density / length);
            ex = ox + dx * scale; ey = oy + dy * scale;
            transformGizmoAxisScreen[axis * 2] = ex - ox;
            transformGizmoAxisScreen[axis * 2 + 1] = ey - oy;
            float t = ((x - ox) * (ex - ox) + (y - oy) * (ey - oy))
                    / Math.max(1f, (ex - ox) * (ex - ox) + (ey - oy) * (ey - oy));
            t = Math.max(0f, Math.min(1f, t));
            // Keep the gizmo origin available for object taps; axes become
            // draggable just beyond the center handle.
            if (t < 0.16f) continue;
            float distance = (float) Math.hypot(x - (ox + (ex - ox) * t), y - (oy + (ey - oy) * t));
            if (distance < best) { best = distance; selected = axis; }
        }
        return selected;
    }

    private boolean beginMoveGizmo(float x, float y) {
        int axis = hitMoveGizmo(x, y);
        if (axis < 0) return false;
        float[] current = engineSurface.getSelectedTransform();
        if (current == null || current.length < 9) return false;
        transformGizmoStart = current.clone();
        transformGizmoAxis = axis;
        transformGizmoPlaneBasis = null;
        if (axis == 3) {
            float[] projected = projectedGizmo();
            if (projected != null) {
                float ox = screenX(projected[0]), oy = screenY(projected[1]);
                transformGizmoPlaneBasis = new float[]{
                        screenX(projected[4]) - ox, screenY(projected[5]) - oy,
                        screenX(projected[12]) - ox, screenY(projected[13]) - oy
                };
            }
        }
        transformGizmoLastX = x;
        transformGizmoLastY = y;
        transformGizmoDragging = true;
        engineSurface.beginTransformEdit();
        return true;
    }

    private void updateMoveGizmo(float x, float y) {
        if (!transformGizmoDragging || transformGizmoStart == null || transformGizmoAxis < 0) return;
        if (transformGizmoAxis == 3) {
            float screenDx = x - transformGizmoLastX;
            float screenDy = y - transformGizmoLastY;
            float[] next = transformGizmoStart.clone();
            if (transformMode == 0) {
                float dx = screenDx * 0.018f;
                float dz = screenDy * 0.018f;
                if (transformGizmoPlaneBasis != null) {
                    float ax = transformGizmoPlaneBasis[0], ay = transformGizmoPlaneBasis[1];
                    float bx = transformGizmoPlaneBasis[2], by = transformGizmoPlaneBasis[3];
                    float determinant = ax * by - ay * bx;
                    if (Math.abs(determinant) > 0.0001f) {
                        dx = (screenDx * by - screenDy * bx) / determinant;
                        dz = (ax * screenDy - ay * screenDx) / determinant;
                    }
                }
                next[0] += dx;
                next[2] += dz;
            } else if (transformMode == 2) {
                next[4] += screenDx * 0.6f;
            } else {
                float factor = 1.0f + (-screenDy * 0.01f);
                next[6] = Math.max(0.01f, next[6] * factor);
                next[7] = Math.max(0.01f, next[7] * factor);
                next[8] = Math.max(0.01f, next[8] * factor);
            }
            transformGizmoStart = next;
            transformGizmoLastX = x;
            transformGizmoLastY = y;
            engineSurface.updateSelectedTransform(next);
            invalidate();
            return;
        }
        float ax = transformGizmoAxisScreen[transformGizmoAxis * 2];
        float ay = transformGizmoAxisScreen[transformGizmoAxis * 2 + 1];
        float lengthSquared = ax * ax + ay * ay;
        if (lengthSquared < 1f) return;
        float delta = ((x - transformGizmoLastX) * ax + (y - transformGizmoLastY) * ay)
                / lengthSquared;
        float[] next = transformGizmoStart.clone();
        if (transformMode == 0) {
            next[transformGizmoAxis] += delta;
        } else if (transformMode == 2) {
            next[3 + transformGizmoAxis] += delta * 2.0f;
        } else {
            next[6 + transformGizmoAxis] = Math.max(0.01f,
                    next[6 + transformGizmoAxis] * (1.0f + delta * 0.02f));
        }
        transformGizmoStart = next;
        transformGizmoLastX = x;
        transformGizmoLastY = y;
        engineSurface.updateSelectedTransform(next);
        invalidate();
    }

    private void endMoveGizmo() {
        transformGizmoDragging = false;
        transformGizmoAxis = -1;
        transformGizmoStart = null;
        transformGizmoAxisScreen = null;
        transformGizmoPlaneBasis = null;
    }

    private void finishObjectSelectionTap(float x, float y) {
        engineSurface.selectAt(x, y, selected -> {
            showMoveGizmo = selected;
            if (selected) {
                long now = android.os.SystemClock.uptimeMillis();
                boolean doubleTap = lastSelectionTapTime > 0L
                        && now - lastSelectionTapTime <= 360L
                        && Math.hypot(x - lastSelectionTapX, y - lastSelectionTapY) <= 34.0f * density;
                if (doubleTap) {
                    lastSelectionTapTime = 0L;
                    engineSurface.focusSelected();
                } else {
                    lastSelectionTapTime = now;
                    lastSelectionTapX = x;
                    lastSelectionTapY = y;
                }
            } else {
                lastSelectionTapTime = 0L;
            }
            invalidate();
        });
    }

    private void drawStick(Canvas canvas, float centerX, float knobX,
                           float knobY, boolean active, String label) {
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0x55303030);
        canvas.drawCircle(centerX, centerY, joystickRadius, paint);

        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(2.0f * density);
        paint.setColor(0x99FFFFFF);
        canvas.drawCircle(centerX, centerY, joystickRadius, paint);

        paint.setStyle(Paint.Style.FILL);
        paint.setColor(active ? 0xDDFF9A00 : 0xAAFFFFFF);
        canvas.drawCircle(knobX, knobY, knobRadius, paint);

        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(1.5f * density);
        paint.setColor(Color.WHITE);
        canvas.drawCircle(knobX, knobY, knobRadius, paint);

        paint.setStyle(Paint.Style.FILL);
        paint.setTextSize(10.0f * density);
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setColor(0xDDFFFFFF);
        canvas.drawText(label, centerX, centerY + joystickRadius + 14.0f * density, paint);
        paint.setTextAlign(Paint.Align.LEFT);
    }

    public void setGameplayMode(boolean enabled) {
        gameplayMode = enabled;
        invalidate();
    }

    private RectF jumpButtonBounds() {
        // Keep Jump above the right LOOK stick with a clear gap. The old
        // bottom-right button overlapped the look-stick hit area, so one
        // finger press could be interpreted as camera look instead of jump.
        float right = getWidth() - 18.0f * density;
        // Leave clearance for the expanded LOOK-stick touch radius, not just
        // the visible joystick ring, so the two controls cannot overlap.
        float bottom = centerY - joystickRadius * 1.65f - 12.0f * density;
        float width = 88.0f * density;
        float height = 58.0f * density;
        return new RectF(right - width, bottom - height, right, bottom);
    }

    private void drawVerticalButtons(Canvas canvas) {
        paint.setStyle(Paint.Style.FILL);
        if (gameplayMode) {
            RectF jump = jumpButtonBounds();
            paint.setColor(movingUp ? 0xFFFFB13B : 0xCC24364A);
            canvas.drawRoundRect(jump, 22.0f * density, 22.0f * density, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(2.0f * density);
            paint.setColor(0xDDFFFFFF);
            canvas.drawRoundRect(jump, 22.0f * density, 22.0f * density, paint);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.WHITE);
            paint.setTextSize(14.0f * density);
            paint.setTypeface(android.graphics.Typeface.DEFAULT_BOLD);
            paint.setTextAlign(Paint.Align.CENTER);
            canvas.drawText("JUMP", jump.centerX(), jump.centerY() + 5.0f * density, paint);
            paint.setTypeface(android.graphics.Typeface.DEFAULT);
        } else {
            paint.setColor(movingUp ? 0xFFFF9A00 : 0x88303030);
            canvas.drawRoundRect(upButton, 7.0f * density, 7.0f * density, paint);
            paint.setColor(movingDown ? 0xFFFF9A00 : 0x88303030);
            canvas.drawRoundRect(downButton, 7.0f * density, 7.0f * density, paint);
            paint.setColor(Color.WHITE);
            paint.setTextSize(18.0f * density);
            paint.setTextAlign(Paint.Align.CENTER);
            canvas.drawText("+", upButton.centerX(), upButton.centerY() + 6.0f * density, paint);
            canvas.drawText("-", downButton.centerX(), downButton.centerY() + 6.0f * density, paint);
        }
        paint.setTextAlign(Paint.Align.LEFT);
    }

    private boolean insideStick(float x, float y, float centerX) {
        float dx = x - centerX;
        float dy = y - centerY;
        return dx * dx + dy * dy <= joystickRadius * joystickRadius * 2.5f;
    }

    private void updateStick(float x, float y, boolean look) {
        float centerX = look ? rightCenterX : leftCenterX;
        float dx = x - centerX;
        float dy = y - centerY;
        float distance = (float) Math.sqrt(dx * dx + dy * dy);

        if (distance > joystickRadius) {
            float scale = joystickRadius / distance;
            dx *= scale;
            dy *= scale;
        }

        float knobX = centerX + dx;
        float knobY = centerY + dy;
        float horizontal = dx / joystickRadius;
        float vertical = -dy / joystickRadius;

        if (look) {
            rightKnobX = knobX;
            rightKnobY = knobY;
            engineSurface.setLookJoystick(horizontal, -vertical);
        } else {
            leftKnobX = knobX;
            leftKnobY = knobY;
            engineSurface.setJoystick(vertical, horizontal);
        }
        invalidate();
    }

    private void resetMoveStick() {
        moveActive = false;
        movePointerId = -1;
        leftKnobX = leftCenterX;
        leftKnobY = centerY;
        engineSurface.setJoystick(0.0f, 0.0f);
        invalidate();
    }

    private void resetLookStick() {
        lookActive = false;
        lookPointerId = -1;
        rightKnobX = rightCenterX;
        rightKnobY = centerY;
        engineSurface.setLookJoystick(0.0f, 0.0f);
        invalidate();
    }

    private void updateVerticalMovement() {
        float movement = (movingUp ? 1.0f : 0.0f) - (movingDown ? 1.0f : 0.0f);
        engineSurface.setVerticalMovement(movement);
        invalidate();
    }

    private void releasePointer(int pointerId, float x, float y) {
        if (pointerId == movePointerId) resetMoveStick();
        if (pointerId == lookPointerId) resetLookStick();

        if (pointerId == upPointerId) {
            upPointerId = -1;
            movingUp = false;
        }
        if (pointerId == downPointerId) {
            downPointerId = -1;
            movingDown = false;
        }
        updateVerticalMovement();
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        // Leave the top editor toolbar interactive while this transparent overlay
        // captures viewport touches across the full screen.
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN && event.getY() < 48.0f * density) return false;
        int index = event.getActionIndex();
        int pointerId = event.getPointerId(index);
        float x = event.getX(index);
        float y = event.getY(index);
        if (action == MotionEvent.ACTION_DOWN && showMoveGizmo) {
            int[] modes = {0, 2, 3};
            for (int i = 0; i < 3; i++) {
                if (transformModeButton(i).contains(x, y)) {
                    transformMode = modes[i];
                    engineSurface.setTransformMode(transformMode);
                    invalidate();
                    return true;
                }
            }
        }

        switch (action) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN:
                RectF activeJumpButton = gameplayMode ? jumpButtonBounds() : upButton;
                boolean controlTouch = insideStick(x, y, leftCenterX)
                        || insideStick(x, y, rightCenterX)
                        || activeJumpButton.contains(x, y)
                        || (!gameplayMode && downButton.contains(x, y));
                if (action == MotionEvent.ACTION_DOWN && !controlTouch && beginMoveGizmo(x, y)) {
                    showMoveGizmo = true;
                    selectionTapCandidate = false;
                    selectionPointerId = -1;
                    invalidate();
                    viewportTouchActive = false;
                    return true;
                }
                if (action == MotionEvent.ACTION_DOWN) {
                    viewportTouchActive = !controlTouch;
                    selectionTapCandidate = !controlTouch;
                    selectionPointerId = selectionTapCandidate ? pointerId : -1;
                    selectionDownX = x;
                    selectionDownY = y;
                    if (!controlTouch) {
                        showMoveGizmo = false;
                        invalidate();
                    }
                } else {
                    selectionTapCandidate = false;
                    selectionPointerId = -1;
                    if (!controlTouch) {
                        showMoveGizmo = false;
                        invalidate();
                    }
                }
                // Navigation controls also count as viewport interaction: keep
                // the work surface clear until the user selects an object again.
                if (controlTouch && showMoveGizmo) {
                    showMoveGizmo = false;
                    invalidate();
                }
                if (viewportTouchActive) engineSurface.handleSculptTouchFromView(event, this);
                if (viewportTouchActive && !controlTouch) engineSurface.dispatchTouchEvent(event);
                // In Play mode Jump is tested before either joystick so a
                // control hit can never be swallowed by the LOOK stick.
                if (gameplayMode && upPointerId == -1 && activeJumpButton.contains(x, y)) {
                    upPointerId = pointerId;
                    movingUp = true;
                    updateVerticalMovement();
                } else if (movePointerId == -1 && insideStick(x, y, leftCenterX)) {
                    movePointerId = pointerId;
                    moveActive = true;
                    updateStick(x, y, false);
                } else if (lookPointerId == -1 && insideStick(x, y, rightCenterX)) {
                    lookPointerId = pointerId;
                    lookActive = true;
                    updateStick(x, y, true);
                } else if (!gameplayMode && upPointerId == -1 && upButton.contains(x, y)) {
                    upPointerId = pointerId;
                    movingUp = true;
                    updateVerticalMovement();
                } else if (!gameplayMode && downPointerId == -1 && downButton.contains(x, y)) {
                    downPointerId = pointerId;
                    movingDown = true;
                    updateVerticalMovement();
                }
                return true;

            case MotionEvent.ACTION_MOVE:
                if (transformGizmoDragging) {
                    updateMoveGizmo(event.getX(), event.getY());
                    return true;
                }
                if (selectionTapCandidate) {
                    int selectionIndex = event.findPointerIndex(selectionPointerId);
                    if (selectionIndex < 0 || Math.hypot(
                            event.getX(selectionIndex) - selectionDownX,
                            event.getY(selectionIndex) - selectionDownY) > 12.0f * density) {
                        selectionTapCandidate = false;
                        selectionPointerId = -1;
                    }
                }
                if (viewportTouchActive) {
                    engineSurface.handleSculptTouchFromView(event, this);
                    engineSurface.dispatchTouchEvent(event);
                }
                if (movePointerId != -1) {
                    int moveIndex = event.findPointerIndex(movePointerId);
                    if (moveIndex >= 0) updateStick(event.getX(moveIndex), event.getY(moveIndex), false);
                }
                if (lookPointerId != -1) {
                    int lookIndex = event.findPointerIndex(lookPointerId);
                    if (lookIndex >= 0) updateStick(event.getX(lookIndex), event.getY(lookIndex), true);
                }
                return true;

            case MotionEvent.ACTION_POINTER_UP:
            case MotionEvent.ACTION_UP:
                if (transformGizmoDragging) {
                    updateMoveGizmo(x, y);
                    endMoveGizmo();
                    return true;
                }
                if (viewportTouchActive) {
                    engineSurface.handleSculptTouchFromView(event, this);
                    engineSurface.dispatchTouchEvent(event);
                }
                if (action == MotionEvent.ACTION_UP && selectionTapCandidate
                        && selectionPointerId == pointerId) {
                    finishObjectSelectionTap(x, y);
                }
                selectionTapCandidate = false;
                selectionPointerId = -1;
                releasePointer(pointerId, x, y);
                if (action == MotionEvent.ACTION_UP) {
                    if (movePointerId != -1) resetMoveStick();
                    if (lookPointerId != -1) resetLookStick();
                    upPointerId = -1;
                    downPointerId = -1;
                    movingUp = false;
                    movingDown = false;
                    updateVerticalMovement();
                    viewportTouchActive = false;
                }
                return true;

            case MotionEvent.ACTION_CANCEL:
                if (transformGizmoDragging) {
                    endMoveGizmo();
                    return true;
                }
                if (viewportTouchActive) {
                    engineSurface.handleSculptTouchFromView(event, this);
                    engineSurface.dispatchTouchEvent(event);
                }
                viewportTouchActive = false;
                selectionTapCandidate = false;
                selectionPointerId = -1;
                lastSelectionTapTime = 0L;
                resetMoveStick();
                resetLookStick();
                upPointerId = -1;
                downPointerId = -1;
                movingUp = false;
                movingDown = false;
                updateVerticalMovement();
                return true;

            default:
                return true;
        }
    }
}
