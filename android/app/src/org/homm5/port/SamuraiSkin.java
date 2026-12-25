package org.homm5.port;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.PorterDuffColorFilter;
import android.graphics.RectF;

/** The "samurai" look of TouchPad. Every number is in the pixels of the 1454x672 design; each
 *  piece stays anchored to its corner or edge of the screen. Art: res/drawable-nodpi/oni_*. */
final class SamuraiSkin {
    private static final float DESIGN_W = 1454, DESIGN_H = 672;

    /* In TouchPad's order of kinds. Boxes of the art: left, top, right, bottom. */
    private static final String[] NAME = { "a", "b", "x", "y", "lb", "rb", "back", "start",
        "l3", "r3", "lt", "rt", "stick_l", "stick_r", "dpad", "helmet" };
    private static final int[][] BOX = {
        { 1243, 442, 1343, 542 }, { 1323, 364, 1421, 462 }, { 1164, 364, 1262, 462 }, { 1243, 283, 1343, 383 },
        { 0, 133, 158, 209 }, { 1296, 132, 1454, 209 }, { 582, 600, 696, 651 }, { 757, 600, 874, 651 },
        { 298, 339, 374, 415 }, { 1054, 339, 1130, 415 }, { 0, 30, 158, 106 }, { 1296, 30, 1454, 106 },
        { 53, 323, 269, 539 }, { 1005, 472, 1177, 644 }, { 244, 474, 424, 654 }, { 696, 14, 757, 74 } };
    /* Touch centre and radius (for the plates: the plate, not its rope). */
    private static final float[][] HIT = {
        { 1293, 492, 50 }, { 1372, 413, 49 }, { 1213, 413, 49 }, { 1293, 333, 50 },
        { 96, 171, 50 }, { 1358, 171, 50 }, { 639, 626, 40 }, { 815, 626, 40 },
        { 336, 377, 38 }, { 1092, 377, 38 }, { 96, 68, 50 }, { 1358, 68, 50 },
        { 161, 431, 108 }, { 1091, 558, 86 }, { 334, 564, 90 }, { 727, 44, 32 } };

    private final Bitmap[] art = new Bitmap[NAME.length];
    private Bitmap decorLeft, decorRight, knobLeft, knobRight;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Paint lit = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF rect = new RectF();
    private float width, height, scale = 1;

    private SamuraiSkin() {
        lit.setColorFilter(new PorterDuffColorFilter(0x50FFE0A0, PorterDuff.Mode.SRC_ATOP));
    }

    /** null if a picture is missing: TouchPad then keeps its classic look. */
    static SamuraiSkin load(Context context) {
        SamuraiSkin skin = new SamuraiSkin();
        for (int i = 0; i < NAME.length; i++) {
            skin.art[i] = bitmap(context, NAME[i]);
            if (skin.art[i] == null) return null;
        }
        skin.decorLeft = bitmap(context, "decor_l");
        skin.decorRight = bitmap(context, "decor_r");
        skin.knobLeft = bitmap(context, "knob_l");
        skin.knobRight = bitmap(context, "knob_r");
        return skin.decorLeft == null || skin.decorRight == null || skin.knobLeft == null
            || skin.knobRight == null ? null : skin;
    }

    private static Bitmap bitmap(Context context, String name) {
        int id = context.getResources().getIdentifier("oni_" + name, "drawable", context.getPackageName());
        return id == 0 ? null : BitmapFactory.decodeResource(context.getResources(), id);
    }

    void size(int w, int h) {
        width = w;
        height = h;
        scale = Math.min(w / DESIGN_W, h / DESIGN_H);
    }

    /* Left third to the left edge, right third to the right, the rest centred; likewise top/bottom. */
    private float screenX(float x, float anchor) {
        if (anchor < DESIGN_W * .35f) return x * scale;
        if (anchor > DESIGN_W * .65f) return width - (DESIGN_W - x) * scale;
        return width / 2 + (x - DESIGN_W / 2) * scale;
    }

    private float screenY(float y, float anchor) {
        return anchor < DESIGN_H * .35f ? y * scale : height - (DESIGN_H - y) * scale;
    }

    float x(int kind) { return screenX(HIT[kind][0], HIT[kind][0]); }
    float y(int kind) { return screenY(HIT[kind][1], HIT[kind][1]); }
    float radius(int kind) { return HIT[kind][2] * scale; }

    /** The clouds and the ring behind the face buttons. */
    void decor(Canvas canvas) {
        picture(canvas, decorLeft, screenX(0, 0), screenY(240, DESIGN_H), 600, 432, paint);
        picture(canvas, decorRight, screenX(900, DESIGN_W), screenY(240, DESIGN_H), 554, 432, paint);
    }

    private void picture(Canvas canvas, Bitmap bitmap, float left, float top, float w, float h, Paint p) {
        rect.set(left, top, left + w * scale, top + h * scale);
        canvas.drawBitmap(bitmap, null, rect, p);
    }

    void control(Canvas canvas, int kind, boolean pressed) {
        int[] b = BOX[kind];
        float left = screenX(b[0], HIT[kind][0]), top = screenY(b[1], HIT[kind][1]);
        int w = b[2] - b[0], h = b[3] - b[1];
        /* Sticks and the D-pad stay put; a button sinks and lights up while held. */
        boolean button = kind < 12;
        canvas.save();
        if (pressed && button) canvas.scale(.92f, .92f, left + w * scale / 2, top + h * scale / 2);
        picture(canvas, art[kind], left, top, w, h, pressed && button ? lit : paint);
        canvas.restore();
    }

    void knob(Canvas canvas, boolean leftStick, float dx, float dy, boolean pressed) {
        int kind = leftStick ? 12 : 13;
        Bitmap bitmap = leftStick ? knobLeft : knobRight;
        float r = bitmap.getWidth() / 2f, travel = radius(kind) * .4f;
        float cx = screenX(leftStick ? 161 : 1092, HIT[kind][0]) + dx * travel;
        float cy = screenY(leftStick ? 431 : 558, HIT[kind][1]) + dy * travel;
        picture(canvas, bitmap, cx - r * scale, cy - r * scale, 2 * r, 2 * r, pressed ? lit : paint);
    }

    void dpad(Canvas canvas, int hatX, int hatY) {
        float r = radius(14);
        paint.setColor(0x70FF8A50);
        if (hatX != 0) canvas.drawCircle(x(14) + hatX * r * .65f, y(14), r * .2f, paint);
        if (hatY != 0) canvas.drawCircle(x(14), y(14) + hatY * r * .65f, r * .2f, paint);
        paint.setColor(0xFF000000);
    }
}
