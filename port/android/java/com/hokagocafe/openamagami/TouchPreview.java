package com.hokagocafe.openamagami;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;
import java.io.IOException;
import java.io.InputStream;
import java.util.function.IntConsumer;

/** The phone on its side with the game's picture and the eight places of the touch buttons; touching one picks it. */
class TouchPreview extends View {
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final Bitmap[] pictures = new Bitmap[8];
    private final String[] actions = new String[8];
    private final Activity activity;
    private final IntConsumer pick;
    private float scale = 1, alpha = 0.45f;

    TouchPreview(Activity activity, IntConsumer pick) {
        super(activity);
        this.activity = activity;
        this.pick = pick;
        setContentDescription(activity.getString(R.string.touch_help));
    }

    void show(String[] chosen, float scale, float alpha) {
        this.scale = scale;
        this.alpha = alpha;
        for (int i = 0; i < 8; ++i) {
            actions[i] = chosen[i];
            pictures[i] = null;
            final String file = chosen[i] == null ? null : SettingsActivity.picture(chosen[i]);
            if (file == null) continue;
            try (InputStream in = activity.getAssets().open("skins/ps/" + file + ".png")) {
                pictures[i] = BitmapFactory.decodeStream(in);
            } catch (IOException e) {
                android.util.Log.e("open-amagami", file, e);
            }
        }
        invalidate();
    }

    @Override
    protected void onMeasure(int w, int h) {
        final int width = MeasureSpec.getSize(w);
        setMeasuredDimension(width, width * 9 / 19);
    }

    private float bar() {
        return (getWidth() - getHeight() * 960f / 544f) / 2;
    }

    @Override
    protected void onDraw(Canvas canvas) {
        final float w = getWidth(), h = getHeight(), bar = bar(), round = Ui.dp(activity, 12);
        paint.setAlpha(255);
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xFF000000);
        canvas.drawRoundRect(0, 0, w, h, round, round, paint);
        paint.setColor(0xFF6FA8D6);
        canvas.drawRect(bar, 0, w - bar, h, paint);
        paint.setColor(0xCC2C5F78);
        canvas.drawRoundRect(bar + h * 0.08f, h * 0.68f, w - bar - h * 0.08f, h * 0.95f, round / 2, round / 2, paint);
        paint.setColor(0xFFFFFFFF);
        paint.setAlpha(Math.round(255 * alpha));
        paint.setTextAlign(Paint.Align.CENTER);
        paint.setTextSize(h / 8);
        canvas.drawText("\u2699\uFE0E", bar / 2, h * 0.9f + h / 24, paint);
        for (int i = 0; i < 8; ++i) {
            if (actions[i] == null) continue;  // under the cross
            final boolean cross = "dpad".equals(actions[i]);
            final float cx = i >= 4 ? w - bar / 2 : bar / 2, cy = h * (i % 4 + (cross ? 1 : 0.5f)) / rows(i / 4), one = h / 5.5f * scale;
            final float size = cross ? Math.min(Math.min(one * 1.5f, Math.max(bar, one)), 2 * h / rows(i / 4)) : Math.min(one, h / rows(i / 4)) * 0.72f;
            if (pictures[i] != null) {
                final float k = size / Math.max(pictures[i].getWidth(), pictures[i].getHeight());
                final float dx = pictures[i].getWidth() * k / 2, dy = pictures[i].getHeight() * k / 2;
                paint.setAlpha(Math.round(255 * alpha));
                canvas.drawBitmap(pictures[i], null, new RectF(cx - dx, cy - dy, cx + dx, cy + dy), paint);
            } else if ("ff".equals(actions[i])) {
                paint.setColor(0xFFFFFFFF);
                paint.setAlpha(Math.round(255 * alpha));
                paint.setTextAlign(Paint.Align.CENTER);
                paint.setTextSize(size);
                paint.setFakeBoldText(true);
                canvas.drawText("\u00BB", cx, cy + size * 0.3f, paint);
            } else {  // an empty place
                paint.setColor(0xFF777777);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth(Ui.dp(activity, 1));
                canvas.drawCircle(cx, cy, h / 18, paint);
                paint.setStyle(Paint.Style.FILL);
            }
        }
    }

    @Override
    public boolean onTouchEvent(MotionEvent e) {
        if (e.getAction() == MotionEvent.ACTION_DOWN) return side(e.getX()) >= 0;
        if (e.getAction() == MotionEvent.ACTION_UP && side(e.getX()) >= 0) {
            performClick();
            final int side = side(e.getX()), row = (int) Math.max(0, e.getY() * rows(side) / getHeight());
            if (row < 4) pick.accept(side * 4 + row - (actions[side * 4 + row] == null ? 1 : 0));
        }
        return true;
    }

    @Override
    public boolean performClick() {
        return super.performClick();
    }

    /** The left bar has a fifth place, the gear's, which is not chosen. */
    private static int rows(int side) {
        return side == 0 ? 5 : 4;
    }

    private int side(float x) {
        final float reach = Math.max(bar(), Ui.dp(activity, 48));  // at least a finger wide
        return x < reach ? 0 : x > getWidth() - reach ? 1 : -1;
    }
}
