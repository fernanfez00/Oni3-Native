package org.homm5.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.SystemClock;
import android.view.MotionEvent;
import android.view.View;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** On-screen Xbox 360 controller. While shown it takes every touch, so a finger beside a button
 *  is not a mouse click in the game; the button at the top hides it. */
final class TouchPad extends View {
    /* Kinds: 0..9 are pad buttons (A B X Y LB RB Back Start LS RS), then the rest. */
    private static final int LT = 10, RT = 11, STICK_L = 12, STICK_R = 13, DPAD = 14, TOGGLE = 15, COUNT = 16;
    private static final String[] LABEL = { "A", "B", "X", "Y", "LB", "RB", "BACK", "START",
        "L3", "R3", "LT", "RT", "", "", "", "🎮" };
    private static final int[] COLOR = { 0xFF4CAF50, 0xFFE53935, 0xFF1E88E5, 0xFFFBC02D };
    private static final long MIN_PRESS_MS = 90;   // the game samples once a frame

    private static final class Control { float x, y, r; }

    private final Control[] controls = new Control[COUNT];
    private final Map<Integer, Integer> held = new HashMap<>();   // pointer id -> control
    private final long[] pressedAt = new long[COUNT];
    private final long[] holdUntil = new long[COUNT];
    private final float[] stick = new float[4];                   // lx ly rx ry
    private int hatX, hatY;
    private boolean shown = true;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final GamepadInput sink;
    private final Runnable expire = this::publish;

    private final SamuraiSkin skin;                               // null: the classic look

    /** theme is the launcher's "touch_theme": "classic", else the samurai art. */
    TouchPad(Context context, GamepadInput sink, String theme) {
        super(context);
        this.sink = sink;
        skin = "classic".equals(theme) ? null : SamuraiSkin.load(context);
        for (int i = 0; i < COUNT; i++) controls[i] = new Control();
    }

    private void place(int kind, float x, float y, float r) {
        Control c = controls[kind];
        c.x = x; c.y = y; c.r = r;
    }

    @Override protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        if (skin != null) {
            skin.size(w, h);
            for (int i = 0; i < COUNT; i++) place(i, skin.x(i), skin.y(i), skin.radius(i));
            return;
        }
        float u = Math.min(h / 10f, w / 17f);
        place(LT, 1.6f * u, 1.0f * u, .65f * u);
        place(4, 1.6f * u, 2.5f * u, .65f * u);
        place(RT, w - 1.6f * u, 1.0f * u, .65f * u);
        place(5, w - 1.6f * u, 2.5f * u, .65f * u);
        place(STICK_L, 2.4f * u, h - 3.6f * u, 1.5f * u);
        place(DPAD, 5.0f * u, h - 1.6f * u, 1.2f * u);
        place(8, 5.0f * u, h - 4.4f * u, .5f * u);
        float fx = w - 2.4f * u, fy = h - 3.9f * u, d = 1.15f * u;
        place(0, fx, fy + d, .65f * u);
        place(1, fx + d, fy, .65f * u);
        place(2, fx - d, fy, .65f * u);
        place(3, fx, fy - d, .65f * u);
        place(STICK_R, w - 5.4f * u, h - 1.7f * u, 1.2f * u);
        place(9, w - 5.4f * u, h - 4.4f * u, .5f * u);
        place(6, w / 2f - 1.3f * u, h - .7f * u, .55f * u);
        place(7, w / 2f + 1.3f * u, h - .7f * u, .55f * u);
        place(TOGGLE, w / 2f, .7f * u, .45f * u);
    }

    private int hit(float x, float y) {
        int best = -1;
        float nearest = 1.25f;                                    // a little beyond the rim
        for (int i = 0; i < COUNT; i++) {
            if (!shown && i != TOGGLE) continue;
            Control c = controls[i];
            float d = (float) Math.hypot(x - c.x, y - c.y) / Math.max(1, c.r);
            if (d < nearest) { nearest = d; best = i; }
        }
        return best;
    }

    private static boolean analog(int kind) { return kind == STICK_L || kind == STICK_R || kind == DPAD; }

    private void press(int kind) {
        if (kind >= 0 && !held.containsValue(kind)) pressedAt[kind] = SystemClock.uptimeMillis();
    }

    /** Call after the pointer is out of {@code held}. */
    private void let(int kind) {
        if (kind < 0 || held.containsValue(kind)) return;
        if (kind == STICK_L) stick[0] = stick[1] = 0;
        else if (kind == STICK_R) stick[2] = stick[3] = 0;
        else if (kind == DPAD) hatX = hatY = 0;
        else holdUntil[kind] = pressedAt[kind] + MIN_PRESS_MS;
    }

    private void track(int kind, float x, float y) {
        Control c = controls[kind];
        float dx = (x - c.x) / c.r, dy = (y - c.y) / c.r;
        if (kind == DPAD) {
            hatX = dx > .35f ? 1 : dx < -.35f ? -1 : 0;
            hatY = dy > .35f ? 1 : dy < -.35f ? -1 : 0;
            return;
        }
        float length = (float) Math.hypot(dx, dy);
        if (length > 1) { dx /= length; dy /= length; }
        int base = kind == STICK_L ? 0 : 2;
        stick[base] = dx;
        stick[base + 1] = dy;
    }

    @Override public boolean onTouchEvent(MotionEvent e) {
        int action = e.getActionMasked(), index = e.getActionIndex();
        if (action == MotionEvent.ACTION_DOWN || action == MotionEvent.ACTION_POINTER_DOWN) {
            int kind = hit(e.getX(index), e.getY(index));
            if (kind == TOGGLE) {
                reset();
                shown = !shown;
                invalidate();
                return true;
            }
            if (!shown) return false;
            press(kind);
            held.put(e.getPointerId(index), kind);
            if (kind >= 0 && analog(kind)) track(kind, e.getX(index), e.getY(index));
        } else if (action == MotionEvent.ACTION_MOVE) {
            for (int i = 0; i < e.getPointerCount(); i++) {
                Integer kind = held.get(e.getPointerId(i));
                if (kind == null) continue;
                if (kind >= 0 && analog(kind)) { track(kind, e.getX(i), e.getY(i)); continue; }
                int now = hit(e.getX(i), e.getY(i));              // slide from one button to another
                if (now == kind || now == TOGGLE || (now >= 0 && analog(now))) continue;
                held.remove(e.getPointerId(i));
                let(kind);
                press(now);
                held.put(e.getPointerId(i), now);
            }
        } else if (action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) {
            Integer kind = held.remove(e.getPointerId(index));
            if (kind != null) let(kind);
        } else if (action == MotionEvent.ACTION_CANCEL) {
            reset();
            return true;
        }
        publish();
        return true;
    }

    private void publish() {
        long now = SystemClock.uptimeMillis(), next = 0;
        boolean[] down = new boolean[COUNT];
        for (int kind : held.values()) if (kind >= 0) down[kind] = true;
        for (int i = 0; i <= RT; i++) {
            if (down[i] || holdUntil[i] <= now) continue;
            down[i] = true;
            if (next == 0 || holdUntil[i] < next) next = holdUntil[i];
        }
        int buttons = 0;
        for (int i = 0; i < LT; i++) if (down[i]) buttons |= 1 << i;
        sink.virtual(buttons, stick[0], stick[1], stick[2], stick[3], down[LT] ? 1 : 0, down[RT] ? 1 : 0, hatX, hatY);
        removeCallbacks(expire);
        if (next != 0) postDelayed(expire, next - now);
        invalidate();
    }

    /** Releases everything, for a pause or a lost gesture. */
    void reset() {
        held.clear();
        for (int i = 0; i < COUNT; i++) holdUntil[i] = 0;
        stick[0] = stick[1] = stick[2] = stick[3] = 0;
        hatX = hatY = 0;
        publish();
    }

    private void drawSkin(Canvas canvas) {
        if (shown) skin.decor(canvas);
        for (int i = 0; i < COUNT; i++) {
            if (!shown && i != TOGGLE) continue;
            boolean on = held.containsValue(i);
            skin.control(canvas, i, on);
            if (i == STICK_L) skin.knob(canvas, true, stick[0], stick[1], on);
            else if (i == STICK_R) skin.knob(canvas, false, stick[2], stick[3], on);
            else if (i == DPAD) skin.dpad(canvas, hatX, hatY);
        }
    }

    @Override protected void onDraw(Canvas canvas) {
        if (skin != null) {
            drawSkin(canvas);
            return;
        }
        for (int i = 0; i < COUNT; i++) {
            if (!shown && i != TOGGLE) continue;
            Control c = controls[i];
            boolean on = held.containsValue(i);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(on ? 0x90FFFFFF : 0x50000000);
            canvas.drawCircle(c.x, c.y, c.r, paint);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(Math.max(2, c.r * .07f));
            paint.setColor(i < COLOR.length ? COLOR[i] & 0xB0FFFFFF : 0x90FFFFFF);
            canvas.drawCircle(c.x, c.y, c.r, paint);
            paint.setStyle(Paint.Style.FILL);
            if (i == STICK_L || i == STICK_R) {
                int base = i == STICK_L ? 0 : 2;
                paint.setColor(0x90FFFFFF);
                canvas.drawCircle(c.x + stick[base] * c.r * .6f, c.y + stick[base + 1] * c.r * .6f, c.r * .45f, paint);
            } else if (i == DPAD) {
                paint.setColor(0x90FFFFFF);
                float a = c.r * .22f, b = c.r * .75f;
                canvas.drawRect(c.x - a, c.y - b, c.x + a, c.y + b, paint);
                canvas.drawRect(c.x - b, c.y - a, c.x + b, c.y + a, paint);
            } else {
                paint.setColor(i < COLOR.length ? COLOR[i] : 0xE0FFFFFF);
                paint.setTextAlign(Paint.Align.CENTER);
                paint.setTextSize(c.r * (LABEL[i].length() > 2 ? .55f : .9f));
                canvas.drawText(LABEL[i], c.x, c.y - (paint.ascent() + paint.descent()) / 2, paint);
            }
        }
    }
}
