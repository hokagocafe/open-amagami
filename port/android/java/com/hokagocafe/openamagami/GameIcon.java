package com.hokagocafe.openamagami;

import android.app.Activity;
import android.app.ActivityManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.BitmapShader;
import android.graphics.Canvas;
import android.graphics.Matrix;
import android.graphics.Paint;
import android.graphics.Shader;
import android.graphics.drawable.Icon;
import java.io.File;
import java.util.Collections;

/**
 * The game's own icon (sce_sys/icon0.png of the player's copy), as the desktop program shows it once a game is there. Android
 * does not let an app change its launcher icon to a picture that is not in its package, so on the home screen the icon is
 * a pinned shortcut beside the app's own.
 */
final class GameIcon {
    static final String PLAY = "com.hokagocafe.openamagami.PLAY";
    private static final String ID = "game";

    private GameIcon() {}

    /** The picture, or null when the copy has none. */
    static Bitmap load(Context context) {
        final File game = new File(context.getExternalFilesDir(null), "game");
        if (new File(game, "incomplete").exists()) return null;
        for (String base : new String[] {"", "app/PCSG00291/", "extracted/"}) {
            final Bitmap b = BitmapFactory.decodeFile(new File(game, base + "sce_sys/icon0.png").getPath());
            if (b != null) return b;
        }
        return null;
    }

    /** The icon and name in the list of recent apps. */
    @SuppressWarnings("deprecation")  // the newer way takes only pictures of the package
    static void showInRecents(Activity activity) {
        final Bitmap icon = load(activity);
        if (icon != null) activity.setTaskDescription(new ActivityManager.TaskDescription(activity.getString(R.string.app_name), icon));
    }

    static boolean canPin(Context context) {
        final ShortcutManager m = context.getSystemService(ShortcutManager.class);
        return m != null && m.isRequestPinShortcutSupported() && !pinned(m);
    }

    private static boolean pinned(ShortcutManager m) {
        for (ShortcutInfo s : m.getPinnedShortcuts())
            if (s.getId().equals(ID)) return true;
        return false;
    }

    /** Asks the system to put the shortcut on the home screen (it asks the player); one already there is brought up to date. */
    static void pin(Context context) {
        final ShortcutManager m = context.getSystemService(ShortcutManager.class);
        final Bitmap picture = load(context);
        if (m == null || picture == null) return;
        final ShortcutInfo shortcut = new ShortcutInfo.Builder(context, ID).setShortLabel("Amagami")
                .setIcon(Icon.createWithAdaptiveBitmap(adaptive(picture)))
                .setIntent(new Intent(PLAY).setClass(context, SetupActivity.class)).build();
        if (pinned(m)) m.updateShortcuts(Collections.singletonList(shortcut));
        else if (m.isRequestPinShortcutSupported()) m.requestPinShortcut(shortcut, null);
    }

    /** An adaptive icon shows the middle 72 of 108 parts: the picture goes there and its edges go on around it. */
    private static Bitmap adaptive(Bitmap picture) {
        final int size = 432;
        final float inner = size * 72f / 108f, k = inner / picture.getWidth();
        final BitmapShader shader = new BitmapShader(picture, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP);
        final Matrix place = new Matrix();
        place.setScale(k, k);
        place.postTranslate((size - inner) / 2, (size - picture.getHeight() * k) / 2);
        shader.setLocalMatrix(place);
        final Paint paint = new Paint(Paint.FILTER_BITMAP_FLAG);
        paint.setShader(shader);
        final Bitmap out = Bitmap.createBitmap(size, size, Bitmap.Config.ARGB_8888);
        new Canvas(out).drawPaint(paint);
        return out;
    }
}
