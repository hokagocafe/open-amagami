package com.hokagocafe.openamagami;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.os.Bundle;
import android.view.Gravity;
import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.util.Arrays;

/**
 * The settings, kept in the native program's config.ini: the touch buttons, and the rows of port_settings.cpp that mean
 * something on a phone (the game's own "Port options" screen shows the same ones). A running game takes them when it is back.
 */
public class SettingsActivity extends Activity {
    /** The places of the touch buttons, their defaults and what can stand in one, as in sdl_main.cpp. */
    private static final String[] PLACES = {"touch_l1", "touch_l2", "touch_l3", "touch_l4", "touch_r1", "touch_r2", "touch_r3", "touch_r4"};
    private static final String[] DEFAULTS = {"ff", "l", "dpad", "none", "triangle", "square", "confirm", "cancel"};
    private static final String[] ACTIONS = {"none", "ff", "confirm", "cancel", "triangle", "square", "l", "r", "l2", "r2", "start", "select", "dpad"};
    static final String FROM_GAME = "from_game";

    private Config config;
    private LinearLayout column, card;
    private TouchPreview preview;

    /** The picture of an action in skins/ps, null for one without. */
    static String picture(String action) {
        switch (action) {
            case "start": return "options";
            case "select": return "share";
            case "l": return "l1";
            case "r": return "r1";
            case "cancel": return "cross";
            case "confirm": return "circle";
            case "l2": case "r2": case "triangle": case "square": case "dpad": return action;
            default: return null;
        }
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        config = new Config(this);
        build();
    }

    @Override
    public void finish() {
        super.finish();
        if (getIntent().getBooleanExtra(FROM_GAME, false)) startActivity(new Intent(this, GameActivity.class));  // the running one
    }

    private void build() {
        column = Ui.screen(this);
        TextView title = Ui.text(this, getString(R.string.settings), 26, R.color.text);
        title.setTypeface(null, android.graphics.Typeface.BOLD);
        column.addView(title);

        if (getIntent().getBooleanExtra(FROM_GAME, false))
            column.addView(Ui.button(this, R.string.back_to_game, true, v -> finish()), Ui.wide(this, 16));

        section(R.string.touch_buttons);
        row(R.string.touch_show, "touch_buttons", new String[] {"on", "off"}, getResources().getStringArray(R.array.shown_hidden), 0);
        final boolean hidden = config.get("touch_buttons").equals("off");
        TextView help = Ui.text(this, getString(hidden ? R.string.touch_hidden_help : R.string.touch_help), 14, R.color.text_soft);
        help.setPadding(Ui.dp(this, 16), Ui.dp(this, 14), Ui.dp(this, 16), hidden ? Ui.dp(this, 14) : 0);
        card.addView(help);
        preview = null;
        if (!hidden) touchRows();

        section(R.string.picture);
        row(R.string.aspect, "aspect", new String[] {"fit", "blur", "fill", "stretch"}, getResources().getStringArray(R.array.aspects), 0);
        row(R.string.filter, "filter", new String[] {"smooth", "sharp", "bicubic", "lanczos", "sharpen", "pixels"}, getResources().getStringArray(R.array.filters), 0);
        row(R.string.render, "render", new String[] {"auto", "1", "2", "3"}, getResources().getStringArray(R.array.renders), 0);
        row(R.string.brightness, "brightness", new String[] {"80", "90", "100", "110", "120", "130"}, new String[] {"80 %", "90 %", "100 %", "110 %", "120 %", "130 %"}, 2);
        row(R.string.fps, "fps", new String[] {"off", "on"}, getResources().getStringArray(R.array.off_on), 0);

        section(R.string.game);
        row(R.string.ffspeed, "ffspeed", new String[] {"2", "4", "8", "max"}, getResources().getStringArray(R.array.speeds), 3);
        row(R.string.splash, "splash", new String[] {"off", "on"}, getResources().getStringArray(R.array.off_on), 1);

        showTouch();
    }

    /** What only matters while the touch buttons are shown: which ones, their size and opacity. */
    private void touchRows() {
        preview = new TouchPreview(this, this::pickAction);
        LinearLayout.LayoutParams p = Ui.wide(this, 12);
        p.setMargins(Ui.dp(this, 16), Ui.dp(this, 12), Ui.dp(this, 16), Ui.dp(this, 8));
        card.addView(preview, p);
        row(R.string.touch_size, "touch_size", new String[] {"small", "normal", "large"}, getResources().getStringArray(R.array.sizes), 1);
        row(R.string.touch_opacity, "touch_opacity", new String[] {"25", "45", "70", "100"}, new String[] {"25 %", "45 %", "70 %", "100 %"}, 1);
        TextView reset = line(getString(R.string.touch_reset), "");
        reset.setOnClickListener(v -> {
            for (String key : PLACES) config.set(key, "");
            config.set("touch_size", "");
            config.set("touch_opacity", "");
            build();
        });
    }

    private void section(int title) {
        column.addView(Ui.heading(this, title), Ui.wide(this, 28));
        card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setBackground(Ui.shape(this, R.color.card, 20));
        card.setClipToOutline(true);
        column.addView(card, Ui.wide(this, 8));
    }

    /** A line of the card with a value at its end; returns the view that shows the value and takes the touch. */
    private TextView line(String label, String value) {
        LinearLayout line = new LinearLayout(this);
        line.setGravity(Gravity.CENTER_VERTICAL);
        line.setMinimumHeight(Ui.dp(this, 56));
        line.setPadding(Ui.dp(this, 16), Ui.dp(this, 8), Ui.dp(this, 16), Ui.dp(this, 8));
        line.setBackground(Ui.touchable(this, Ui.shape(this, R.color.card, 0)));
        line.addView(Ui.text(this, label, 16, R.color.text), new LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1));
        TextView shown = new TextView(this) {
            @Override
            public void setOnClickListener(View.OnClickListener l) {
                line.setOnClickListener(l);
            }
        };
        shown.setText(value);
        shown.setTextSize(15);
        shown.setTextColor(getColor(R.color.accent_text));
        shown.setGravity(Gravity.END);
        shown.setPadding(Ui.dp(this, 12), 0, 0, 0);
        line.addView(shown);
        card.addView(line);
        return shown;
    }

    private void row(int label, String key, String[] values, String[] names, int fallback) {
        final int stored = Arrays.asList(values).indexOf(config.get(key));
        final int[] now = {stored < 0 ? fallback : stored};
        final TextView shown = line(getString(label), names[now[0]]);
        shown.setOnClickListener(v -> new AlertDialog.Builder(this).setTitle(label)
                .setSingleChoiceItems(names, now[0], (d, i) -> {
                    now[0] = i;
                    config.set(key, values[i]);
                    shown.setText(names[i]);
                    if (key.equals("touch_buttons")) build();  // its other rows come and go with it
                    else showTouch();
                    d.dismiss();
                }).setNegativeButton(android.R.string.cancel, null).show());
    }

    private String action(int place) {
        final String stored = config.get(PLACES[place]);
        return Arrays.asList(ACTIONS).contains(stored) ? stored : DEFAULTS[place];
    }

    private void showTouch() {
        if (preview == null) return;
        final String[] chosen = new String[8];
        for (int i = 0; i < 8; ++i) chosen[i] = action(i);
        for (int side = 0; side < 8; side += 4)  // the cross takes two places: null is the one it covers (sdl_main.cpp, configure)
            for (int row = 0; row < 4; ++row) {
                if (!chosen[side + row].equals("dpad")) continue;
                chosen[side + row] = "none";
                row = Math.min(row, 2);
                chosen[side + row] = "dpad";
                chosen[side + ++row] = null;
            }
        final String size = config.get("touch_size"), opacity = config.get("touch_opacity");
        preview.show(chosen, size.equals("small") ? 0.75f : size.equals("large") ? 1.3f : 1f, opacity.isEmpty() ? 0.45f : Integer.parseInt(opacity) / 100f);
    }

    private void pickAction(int place) {
        new AlertDialog.Builder(this).setTitle(R.string.touch_pick)
                .setSingleChoiceItems(getResources().getStringArray(R.array.actions), Arrays.asList(ACTIONS).indexOf(action(place)), (d, i) -> {
                    if (ACTIONS[i].equals("dpad") && place % 4 == 3) config.set(PLACES[place - 1], "dpad");  // it needs the one below
                    else config.set(PLACES[place], ACTIONS[i]);
                    showTouch();
                    d.dismiss();
                }).setNegativeButton(android.R.string.cancel, null).show();
    }
}
