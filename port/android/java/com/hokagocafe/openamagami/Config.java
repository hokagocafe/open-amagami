package com.hokagocafe.openamagami;

import android.content.Context;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;

/** config.ini, the native program's own settings file (sdl_main.cpp's read_setting): one key=value a line. */
final class Config {
    private final File file;

    Config(Context context) {
        file = new File(context.getExternalFilesDir(null), "config.ini");
    }

    private List<String> lines() {
        try {
            if (file.exists()) return new ArrayList<>(Files.readAllLines(file.toPath(), StandardCharsets.UTF_8));
        } catch (IOException e) {
            android.util.Log.e("open-amagami", "config.ini", e);
        }
        return new ArrayList<>();
    }

    String get(String key) {
        for (String line : lines())
            if (line.startsWith(key + "=")) return line.substring(key.length() + 1);
        return "";
    }

    void set(String key, String value) {
        final List<String> lines = lines();
        lines.removeIf(line -> line.startsWith(key + "=") || line.isEmpty());
        lines.add(key + "=" + value);
        final File part = new File(file.getPath() + ".part");
        try {
            Files.write(part.toPath(), lines, StandardCharsets.UTF_8);
            Files.move(part.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING);
        } catch (IOException e) {
            android.util.Log.e("open-amagami", "config.ini", e);
        }
    }
}
