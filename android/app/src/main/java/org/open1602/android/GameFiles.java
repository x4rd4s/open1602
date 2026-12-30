// SPDX-License-Identifier: GPL-3.0-or-later
package org.open1602.android;

import android.content.Context;

import java.io.File;
import java.io.IOException;

/** Where the player's copy of the original game lies: `game` in the app's folder on the shared storage. */
final class GameFiles {
    /** What the engine asks for as well (GameDirectory::missing_file). */
    static final String[] REQUIRED = {"haeuser.cod", "figuren.cod", "toolgfx/stadtfld.col", "gfx/stadtfld.bsh"};

    private GameFiles() {}

    /** The folder of the game's files, there or not; null while the storage is not mounted. */
    static File folder(Context context) {
        File files = context.getExternalFilesDir(null);
        return files == null ? null : new File(files, "game");
    }

    static boolean installed(Context context) {
        File game = folder(context);
        if (game == null) {
            return false;
        }
        for (String path : REQUIRED) {
            if (find(game, path) == null) {
                return false;
            }
        }
        return true;
    }

    /** `path` below `folder`, whatever the case of its letters; null if there is none. */
    private static File find(File folder, String path) {
        File at = folder;
        for (String part : path.split("/")) {
            File next = null;
            String[] names = at.list();
            if (names == null) {
                return null;
            }
            for (String name : names) {
                if (name.equalsIgnoreCase(part)) {
                    next = new File(at, name);
                    break;
                }
            }
            if (next == null) {
                return null;
            }
            at = next;
        }
        return at;
    }

    static void delete(File file) throws IOException {
        File[] children = file.listFiles();
        if (children != null) {
            for (File child : children) {
                delete(child);
            }
        }
        if (file.exists() && !file.delete()) {
            throw new IOException(file.getName());
        }
    }
}
