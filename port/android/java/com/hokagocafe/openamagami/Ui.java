package com.hokagocafe.openamagami;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** The look shared by the app's screens: a centred column of at most 480 dp, cards and round buttons. */
final class Ui {
    private Ui() {}

    static int dp(Activity a, float v) {
        return Math.round(v * a.getResources().getDisplayMetrics().density);
    }

    static LinearLayout.LayoutParams wide(Activity a, float top) {
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        p.topMargin = dp(a, top);
        return p;
    }

    /** Sets a scrolling column as the screen and returns it. */
    static LinearLayout screen(Activity a) {
        LinearLayout column = new LinearLayout(a) {
            @Override
            protected void onMeasure(int w, int h) {
                final int most = dp(a, 480);
                if (MeasureSpec.getSize(w) > most) w = MeasureSpec.makeMeasureSpec(most, MeasureSpec.EXACTLY);
                super.onMeasure(w, h);
            }
        };
        column.setOrientation(LinearLayout.VERTICAL);
        final int side = dp(a, 24);
        column.setPadding(side, side, side, side);
        ScrollView scroll = new ScrollView(a);
        scroll.setFillViewport(true);
        scroll.setFitsSystemWindows(true);
        scroll.setBackgroundColor(a.getColor(R.color.background));
        scroll.addView(column, new ScrollView.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.CENTER_HORIZONTAL));
        a.setContentView(scroll);
        return column;
    }

    static GradientDrawable shape(Activity a, int colour, float radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(a.getColor(colour));
        d.setCornerRadius(dp(a, radius));
        return d;
    }

    static RippleDrawable touchable(Activity a, GradientDrawable shape) {
        return new RippleDrawable(ColorStateList.valueOf(a.getColor(R.color.ripple)), shape, null);
    }

    static TextView text(Activity a, CharSequence text, float size, int colour) {
        TextView t = new TextView(a);
        t.setText(text);
        t.setTextSize(size);
        t.setTextColor(a.getColor(colour));
        return t;
    }

    static TextView button(Activity a, int text, boolean primary, View.OnClickListener action) {
        TextView b = text(a, a.getString(text), primary ? 18 : 16, primary ? R.color.on_accent : R.color.text);
        b.setGravity(Gravity.CENTER);
        b.setMinHeight(dp(a, primary ? 60 : 52));
        b.setPadding(dp(a, 20), dp(a, 8), dp(a, 20), dp(a, 8));
        b.setTypeface(null, android.graphics.Typeface.BOLD);
        b.setBackground(touchable(a, shape(a, primary ? R.color.accent : R.color.card, 26)));
        b.setOnClickListener(action);
        b.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override
            public void onInitializeAccessibilityNodeInfo(View v, android.view.accessibility.AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(v, info);
                info.setClassName("android.widget.Button");
            }
        });
        return b;
    }

    static TextView heading(Activity a, int text) {
        TextView t = text(a, a.getString(text), 14, R.color.accent_text);
        t.setTypeface(null, android.graphics.Typeface.BOLD);
        t.setPadding(dp(a, 4), 0, 0, 0);
        return t;
    }
}
