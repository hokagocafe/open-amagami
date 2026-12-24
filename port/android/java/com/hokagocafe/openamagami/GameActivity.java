package com.hokagocafe.openamagami;

import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.res.AssetManager;
import android.os.Bundle;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import org.libsdl.app.SDLActivity;

/** The game: SDL's activity around libmain.so, in a process of its own so that every start is a clean one. */
public class GameActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "main"};
    }

    @Override
    protected void onCreate(Bundle state) {
        try {
            unpack();
        } catch (Exception e) {
            android.util.Log.e("open-amagami", "unpacking the program's files", e);
        }
        super.onCreate(state);
        GameIcon.showInRecents(this);
    }

    /** The gear beside the picture (called by sdl_main.cpp): the settings, which come back to the game when closed. */
    public void openSettings() {
        runOnUiThread(() -> startActivity(new Intent(this, SettingsActivity.class)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK).putExtra(SettingsActivity.FROM_GAME, true)));
    }

    /** The package's assets (script, skins, art, data) as plain files, which the native code reads; once per installed version. */
    private void unpack() throws Exception {
        PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
        String version = info.versionName + " " + info.lastUpdateTime;
        File root = new File(getFilesDir(), "program"), stamp = new File(root, "version");
        if (stamp.exists() && version.equals(new String(Files.readAllBytes(stamp.toPath()), StandardCharsets.UTF_8))) return;
        for (String folder : new String[] {"script", "skins", "art", "data"}) copy(getAssets(), folder, new File(root, folder));
        Files.write(stamp.toPath(), version.getBytes(StandardCharsets.UTF_8));
    }

    private static void copy(AssetManager assets, String from, File to) throws IOException {
        String[] children = assets.list(from);
        if (children != null && children.length > 0) {
            to.mkdirs();
            for (String child : children) copy(assets, from + "/" + child, new File(to, child));
            return;
        }
        byte[] buffer = new byte[65536];
        try (InputStream in = assets.open(from); FileOutputStream out = new FileOutputStream(to)) {
            for (int n; (n = in.read(buffer)) > 0;) out.write(buffer, 0, n);
        }
    }
}
