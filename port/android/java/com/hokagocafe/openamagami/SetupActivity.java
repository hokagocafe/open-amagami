package com.hokagocafe.openamagami;

import android.app.Activity;
import android.content.Intent;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * The launcher on Android: copies the player's own game into the app's folder, starts it, and carries the saves in and out
 * (uninstalling the app deletes them). The game's files must be copied because the native code opens them by path, which a
 * folder chosen through the system does not give.
 */
public class SetupActivity extends Activity {
    private static final int PICK_GAME = 1, SAVE_EXPORT = 2, SAVE_IMPORT = 3;
    private static final long SPARE = 200L << 20;
    private static final String SAVE_NAME = "vita_[A-Za-z0-9]+\\.(bin|body)";

    /** A file to copy; `to` is relative to the game's folder. */
    private static class Item {
        Uri from;
        String to;
        long size;
    }

    /** One entry of a folder. */
    private static class Entry {
        String id, name;
        boolean folder;
        long size;
    }

    private static volatile boolean working;  // the copy goes on while the screen is made again
    private static volatile boolean cancelled;
    private static volatile SetupActivity shown;
    private static String message = "";
    private static int percent;

    private TextView status;
    private ProgressBar bar;
    private ImageView icon;
    private Bitmap gameIcon;
    private TextView pin, play, choose, cancel, settings, dataTitle, export, restore, again;
    private EarlierVersion earlier;

    private File data() {
        return getExternalFilesDir(null);
    }

    private File game() {
        return new File(data(), "game");
    }

    private File saves() {
        return new File(data(), "save");
    }

    private boolean ready() {
        for (String base : new String[] {"", "app/PCSG00291/", "extracted/"})
            if (new File(game(), base + "SCENARIO.CPK").exists() && new File(game(), base + "AMAGAMI.IMG").exists()
                    && new File(game(), base + "graph/GRAPH.CPK").exists() && !new File(game(), "incomplete").exists()) return true;
        return false;
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (GameIcon.PLAY.equals(getIntent().getAction()) && ready() && !working) {  // from the game's icon on the home screen
            startActivity(new Intent(this, GameActivity.class));
            finish();
            return;
        }
        LinearLayout column = Ui.screen(this);
        icon = new ImageView(this);
        icon.setClipToOutline(true);
        icon.setBackground(Ui.shape(this, R.color.card, 24));
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(Ui.dp(this, 112), Ui.dp(this, 112));
        p.gravity = Gravity.CENTER_HORIZONTAL;
        p.topMargin = Ui.dp(this, 16);
        column.addView(icon, p);
        TextView title = Ui.text(this, getString(R.string.app_name), 26, R.color.text);
        title.setTypeface(null, android.graphics.Typeface.BOLD);
        title.setGravity(Gravity.CENTER);
        column.addView(title, Ui.wide(this, 12));
        status = Ui.text(this, "", 15, R.color.text_soft);
        status.setGravity(Gravity.CENTER);
        status.setLineSpacing(0, 1.15f);
        column.addView(status, Ui.wide(this, 8));
        earlier = new EarlierVersion(this);
        column.addView(earlier, Ui.wide(this, 0));
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        column.addView(bar, Ui.wide(this, 16));
        play = Ui.button(this, R.string.play, true, v -> startActivity(new Intent(this, GameActivity.class)));
        column.addView(play, Ui.wide(this, 24));
        choose = Ui.button(this, R.string.choose, true, v -> pickGame());
        column.addView(choose, Ui.wide(this, 24));
        cancel = Ui.button(this, android.R.string.cancel, false, v -> cancelled = true);
        column.addView(cancel, Ui.wide(this, 24));
        settings = Ui.button(this, R.string.settings, false, v -> startActivity(new Intent(this, SettingsActivity.class)));
        column.addView(settings, Ui.wide(this, 12));
        pin = Ui.button(this, R.string.pin, false, v -> GameIcon.pin(this));
        column.addView(pin, Ui.wide(this, 12));
        dataTitle = Ui.heading(this, R.string.data);
        column.addView(dataTitle, Ui.wide(this, 32));
        export = Ui.button(this, R.string.export_saves, false, v -> startActivityForResult(
                new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip")
                        .putExtra(Intent.EXTRA_TITLE, "open-amagami-saves.zip"), SAVE_EXPORT));
        column.addView(export, Ui.wide(this, 12));
        restore = Ui.button(this, R.string.import_saves, false, v -> startActivityForResult(
                new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
                        .putExtra(Intent.EXTRA_MIME_TYPES, new String[] {"application/zip", "application/x-zip-compressed", "application/octet-stream"}), SAVE_IMPORT));
        column.addView(restore, Ui.wide(this, 12));
        again = Ui.button(this, R.string.choose_again, false, v -> pickGame());
        column.addView(again, Ui.wide(this, 12));
    }

    @Override
    protected void onResume() {
        super.onResume();
        shown = this;
        GameIcon.showInRecents(this);
        refresh();
    }

    @Override
    protected void onDestroy() {
        if (shown == this) shown = null;
        super.onDestroy();
    }

    private void refresh() {
        final boolean ready = ready();
        final String[] files = saves().list((folder, name) -> name.matches(SAVE_NAME));
        if (!ready) gameIcon = null;
        else if (gameIcon == null) gameIcon = GameIcon.load(this);
        if (gameIcon != null) icon.setImageBitmap(gameIcon);
        else icon.setImageResource(R.mipmap.icon);
        earlier.refresh(working);
        pin.setVisibility(gameIcon != null && !working && GameIcon.canPin(this) ? View.VISIBLE : View.GONE);
        play.setVisibility(ready && !working ? View.VISIBLE : View.GONE);
        choose.setVisibility(!ready && !working ? View.VISIBLE : View.GONE);
        again.setVisibility(ready && !working ? View.VISIBLE : View.GONE);
        settings.setVisibility(working ? View.GONE : View.VISIBLE);
        dataTitle.setVisibility(working ? View.GONE : View.VISIBLE);
        cancel.setVisibility(working ? View.VISIBLE : View.GONE);
        bar.setVisibility(working ? View.VISIBLE : View.GONE);
        bar.setProgress(percent);
        export.setVisibility(!working && files != null && files.length > 0 ? View.VISIBLE : View.GONE);
        restore.setVisibility(working ? View.GONE : View.VISIBLE);
        status.setText(!message.isEmpty() ? message : getString(ready ? R.string.ready : R.string.welcome));
        if (working) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    private static void tell(String text, int done) {
        message = text;
        percent = done;
        final SetupActivity a = shown;
        if (a != null) a.runOnUiThread(a::refresh);
    }

    private void pickGame() {
        startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PICK_GAME);
    }

    @Override
    protected void onActivityResult(int request, int result, Intent intent) {
        super.onActivityResult(request, result, intent);
        if (result != RESULT_OK || intent == null || intent.getData() == null || working) return;
        final Uri uri = intent.getData();
        working = true;
        cancelled = false;
        percent = 0;
        message = "";
        new Thread(() -> {
            String text;
            try {
                text = request == PICK_GAME ? importGame(uri) : request == SAVE_EXPORT ? exportSaves(uri) : importSaves(uri);
            } catch (Exception e) {
                android.util.Log.e("open-amagami", "copy", e);
                text = getString(R.string.failed, String.valueOf(e.getMessage()));
            }
            working = false;
            tell(text, 0);
            final SetupActivity a = shown;
            if (request == PICK_GAME && text.equals(getString(R.string.imported)) && a != null) a.runOnUiThread(() -> {
                GameIcon.showInRecents(a);
                GameIcon.pin(a);
            });
        }).start();
    }

    // --- The game -------------------------------------------------------------------------------------------------------

    private List<Entry> list(Uri tree, String id) {
        final List<Entry> out = new ArrayList<>();
        final String[] columns = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE};
        try (Cursor c = getContentResolver().query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, id), columns, null, null, null)) {
            while (c != null && c.moveToNext()) {
                Entry e = new Entry();
                e.id = c.getString(0);
                e.name = c.getString(1);
                e.folder = Document.MIME_TYPE_DIR.equals(c.getString(2));
                e.size = c.getLong(3);
                out.add(e);
            }
        }
        return out;
    }

    private static Entry child(List<Entry> in, String name) {
        for (Entry e : in)
            if (e.name.equalsIgnoreCase(name)) return e;
        return null;
    }

    private void add(Uri tree, Entry e, String to, List<Item> items) {
        if (e.folder) {
            for (Entry c : list(tree, e.id)) add(tree, c, to + "/" + c.name, items);
            return;
        }
        Item it = new Item();
        it.from = DocumentsContract.buildDocumentUriUsingTree(tree, e.id);
        it.to = to;
        it.size = e.size;
        items.add(it);
    }

    /** What the game reads of one of its folders (game_import.cpp's plan), names as the native code expects them. */
    private void addGameFolder(Uri tree, List<Entry> in, String prefix, List<Item> items) {
        for (String name : new String[] {"AMAGAMI.IMG", "SCENARIO.CPK", "eboot.bin", "eboot.elf", "eboot_decrypted.elf"}) {
            Entry e = child(in, name);
            if (e != null && !e.folder) add(tree, e, prefix + name, items);
        }
        Entry graph = child(in, "graph"), sound = child(in, "sound"), about = child(in, "sce_sys");
        if (graph != null) {
            Entry e = child(list(tree, graph.id), "GRAPH.CPK");
            if (e != null) add(tree, e, prefix + "graph/GRAPH.CPK", items);
        }
        if (sound != null) add(tree, sound, prefix + "sound", items);
        if (about != null) {
            Entry e = child(list(tree, about.id), "icon0.png");
            if (e != null) add(tree, e, prefix + "sce_sys/icon0.png", items);
        }
    }

    /** The game in the chosen folder or up to four levels below it: its own folder, or a Vita3K one with app/ and patch/. */
    private List<Item> find(Uri tree) {
        final List<Item> items = new ArrayList<>();
        List<String> level = new ArrayList<>();
        level.add(DocumentsContract.getTreeDocumentId(tree));
        int visited = 0;
        for (int depth = 0; depth <= 4; ++depth) {
            final List<String> next = new ArrayList<>();
            for (String id : level) {
                if (++visited > 500) return items;
                final List<Entry> in = list(tree, id);
                final Entry app = child(in, "app"), patch = child(in, "patch");
                final Entry title = app == null ? null : child(list(tree, app.id), "PCSG00291");
                if (title != null) {
                    addGameFolder(tree, list(tree, title.id), "app/PCSG00291/", items);
                    final Entry update = patch == null ? null : child(list(tree, patch.id), "PCSG00291");
                    if (update != null) addGameFolder(tree, list(tree, update.id), "patch/PCSG00291/", items);
                    return items;
                }
                if (child(in, "AMAGAMI.IMG") != null && child(in, "SCENARIO.CPK") != null) {
                    addGameFolder(tree, in, "", items);
                    return items;
                }
                for (Entry e : in)
                    if (e.folder) next.add(e.id);
            }
            level = next;
        }
        return items;
    }

    private String importGame(Uri tree) throws IOException {
        tell(getString(R.string.searching), 0);
        final List<Item> items = find(tree);
        boolean scenario = false, graph = false;
        final File incomplete = new File(game(), "incomplete");  // until every file is there the game is not offered
        // A file already copied is kept only when an unfinished import of the same folder goes on: another version of the
        // game can have files of the same size.
        final byte[] source = tree.toString().getBytes(StandardCharsets.UTF_8);
        final boolean resumed = incomplete.exists() && java.util.Arrays.equals(source, Files.readAllBytes(incomplete.toPath()));
        long total = 0, replaced = 0, largest = 0;
        for (Item it : items) {
            scenario |= it.to.endsWith("SCENARIO.CPK");
            graph |= it.to.endsWith("GRAPH.CPK");
            total += it.size;
            replaced += Math.min(it.size, new File(game(), it.to).length());
            largest = Math.max(largest, it.size);
        }
        if (!scenario || !graph) return getString(R.string.not_found);
        final long needed = Math.min(total, total - replaced + largest);  // a file is replaced once its copy is whole
        game().mkdirs();
        if (game().getUsableSpace() < needed + SPARE) return getString(R.string.no_space, (needed + SPARE) / 1e9);
        Files.write(incomplete.toPath(), source);
        final byte[] buffer = new byte[1 << 20];
        long done = 0, told = 0;
        for (Item it : items) {
            final File to = new File(game(), it.to), part = new File(game(), it.to + ".part");
            if (resumed && to.length() == it.size && it.size > 0) {
                done += it.size;
                continue;
            }
            to.getParentFile().mkdirs();
            try (InputStream in = getContentResolver().openInputStream(it.from); OutputStream out = new FileOutputStream(part)) {
                for (int n; (n = in.read(buffer)) > 0;) {
                    if (cancelled) {
                        part.delete();
                        return getString(R.string.cancelled);
                    }
                    out.write(buffer, 0, n);
                    done += n;
                    if (System.currentTimeMillis() - told > 250) {
                        told = System.currentTimeMillis();
                        tell(getString(R.string.copying, done / 1e9, total / 1e9), (int) (done * 100 / Math.max(total, 1)));
                    }
                }
            }
            if (part.length() != it.size || !part.renameTo(to)) throw new IOException(it.to);
        }
        final Set<String> kept = new HashSet<>();
        for (Item it : items) kept.add(new File(game(), it.to).getPath());
        for (String folder : new String[] {"", "app", "patch", "extracted", "graph", "sound", "sce_sys"})
            prune(new File(game(), folder), kept, !folder.isEmpty());
        incomplete.delete();
        return getString(R.string.imported);
    }

    /** Deletes what an earlier import left in one of the game's folders and this one does not have. */
    private static void prune(File folder, Set<String> kept, boolean deep) {
        final File[] files = folder.listFiles();
        for (File f : files == null ? new File[0] : files) {
            if (f.isDirectory()) {
                if (deep) prune(f, kept, true);
            } else if (!kept.contains(f.getPath()) && !f.getName().equals("incomplete")) f.delete();
        }
        if (deep) folder.delete();  // only when empty
    }

    // --- Saves ----------------------------------------------------------------------------------------------------------

    private String exportSaves(Uri to) throws IOException {
        final File[] files = saves().listFiles((folder, name) -> name.matches(SAVE_NAME));
        final byte[] buffer = new byte[65536];
        try (ZipOutputStream zip = new ZipOutputStream(getContentResolver().openOutputStream(to, "wt"))) {
            for (File f : files == null ? new File[0] : files) {
                zip.putNextEntry(new ZipEntry(f.getName()));
                try (InputStream in = new FileInputStream(f)) {
                    for (int n; (n = in.read(buffer)) > 0;) zip.write(buffer, 0, n);
                }
                zip.closeEntry();
            }
        }
        return getString(R.string.exported);
    }

    /** Takes only the game's own save files (vita_*), by name; what they replace is kept beside them as *.old. */
    private String importSaves(Uri from) throws IOException {
        final List<File> parts = new ArrayList<>();
        final byte[] buffer = new byte[65536];
        saves().mkdirs();
        try (ZipInputStream zip = new ZipInputStream(getContentResolver().openInputStream(from))) {
            for (ZipEntry e; (e = zip.getNextEntry()) != null;) {
                final String name = new File(e.getName()).getName();
                if (e.isDirectory() || !name.matches(SAVE_NAME)) continue;
                final File part = new File(saves(), name + ".part");
                parts.add(part);
                long size = 0;
                try (OutputStream out = new FileOutputStream(part)) {
                    for (int n; (n = zip.read(buffer)) > 0;) {
                        size += n;
                        if (size > (4 << 20)) throw new IOException(name);
                        out.write(buffer, 0, n);
                    }
                }
            }
        } catch (IOException | RuntimeException e) {  // a damaged file: nothing of it stays, the saves are as they were
            for (File part : parts) part.delete();
            throw e;
        }
        if (parts.isEmpty()) return getString(R.string.no_saves);
        for (File part : parts) {
            final File to = new File(saves(), part.getName().replaceAll("\\.part$", ""));
            if (to.exists() && !to.renameTo(new File(saves(), to.getName() + ".old"))) throw new IOException(to.getName());
            if (!part.renameTo(to)) throw new IOException(to.getName());
        }
        return getString(R.string.restored);
    }
}
