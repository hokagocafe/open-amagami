package com.hokagocafe.openamagami;

import android.app.Activity;
import android.content.Intent;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/**
 * How to carry the saves over from v0.4.2, which this app cannot update (docs/DECISIONS.md, D-068). Seen only while that one is
 * installed. Temporary: to take it out, delete this file, its uses in SetupActivity, the strings "moving" and "open_earlier",
 * the manifest's queries and this file's line in tools/publish/manifest.txt.
 */
class EarlierVersion extends LinearLayout {
    private static final String EARLIER = "com.hokagocafe.openamagami";

    private final Activity activity;

    EarlierVersion(Activity activity) {
        super(activity);
        this.activity = activity;
        setOrientation(VERTICAL);
        TextView steps = Ui.text(activity, activity.getString(R.string.moving), 15, R.color.text);
        steps.setLineSpacing(0, 1.15f);
        steps.setBackground(Ui.shape(activity, R.color.card, 20));
        steps.setPadding(Ui.dp(activity, 16), Ui.dp(activity, 14), Ui.dp(activity, 16), Ui.dp(activity, 14));
        addView(steps, Ui.wide(activity, 16));
        addView(Ui.button(activity, R.string.open_earlier, false, v -> {
            final Intent open = find();
            if (open != null) activity.startActivity(open);
        }), Ui.wide(activity, 12));
    }

    private Intent find() {
        return activity.getPackageManager().getLaunchIntentForPackage(EARLIER);
    }

    /** Looked up again every time the screen is back: the player may have uninstalled it. */
    void refresh(boolean working) {
        setVisibility(!working && find() != null ? View.VISIBLE : View.GONE);
    }
}
