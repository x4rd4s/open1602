// SPDX-License-Identifier: GPL-3.0-or-later
package org.open1602.android;

import android.content.ContentResolver;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

/**
 * Copies the original game from a folder the player chose into the app's own. The engine reads plain
 * files, which Android gives no app outside its folder. The copy gets its name only once it is
 * whole, so one that was cut short is never taken for an installation.
 */
final class GameImport {
    interface Progress {
        void copied(long bytes, long total);
    }

    /** A failure with a text for the player. */
    static final class Failure extends Exception {
        Failure(String message) {
            super(message);
        }
    }

    private static final class Entry {
        final String id;
        final String path;
        final long size;

        Entry(String id, String path, long size) {
            this.id = id;
            this.path = path;
            this.size = size;
        }
    }

    private static final class Child {
        String id;
        String name;
        boolean folder;
        long size;
    }

    private static final long MB = 1024 * 1024;
    /** Deeper than any edition of the game: a folder this deep is not one. */
    private static final int MAX_DEPTH = 8;

    private final Context context;
    private final ContentResolver resolver;
    private final Uri tree;

    GameImport(Context context, Uri tree) {
        this.context = context;
        this.resolver = context.getContentResolver();
        this.tree = tree;
    }

    void run(Progress progress) throws Failure {
        File target = GameFiles.folder(context);
        if (target == null) {
            throw new Failure(context.getString(R.string.setup_error_storage));
        }
        File partial = new File(target.getParentFile(), "game.partial");
        try {
            GameFiles.delete(partial);
            List<Entry> files = new ArrayList<>();
            list(gameFolder(), "", 0, files);
            check(files);
            long total = 0;
            for (Entry file : files) {
                total += file.size;
            }
            if (target.getParentFile().getUsableSpace() < total + 50 * MB) {
                throw new Failure(context.getString(R.string.setup_error_space, total / MB + 50));
            }
            long done = 0;
            for (Entry file : files) {
                done = copy(file, new File(partial, file.path), done, total, progress);
            }
            GameFiles.delete(target);
            if (!partial.renameTo(target)) {
                throw new IOException(target.getPath());
            }
        } catch (IOException | RuntimeException e) {
            // RuntimeException: what the app behind the folder throws (no permission any more, a card removed).
            throw new Failure(context.getString(R.string.setup_error_copy, String.valueOf(e.getMessage())));
        } finally {
            try {
                GameFiles.delete(partial);
            } catch (IOException e) {
                // Left for the next import, which clears it first.
            }
        }
    }

    /** The folder chosen, or the only one in it that holds the game (the folder above was chosen). */
    private String gameFolder() throws IOException {
        String root = DocumentsContract.getTreeDocumentId(tree);
        List<Child> children = children(root);
        if (holdsGame(children)) {
            return root;
        }
        String found = null;
        for (Child child : children) {
            if (child.folder && holdsGame(children(child.id))) {
                if (found != null) {
                    return root;  // several: the player has to say which
                }
                found = child.id;
            }
        }
        return found != null ? found : root;
    }

    private static boolean holdsGame(List<Child> children) {
        for (Child child : children) {
            if (!child.folder && child.name.equalsIgnoreCase(GameFiles.REQUIRED[0])) {
                return true;
            }
        }
        return false;
    }

    private void check(List<Entry> files) throws Failure {
        Set<String> paths = new HashSet<>();
        for (Entry file : files) {
            paths.add(file.path.toLowerCase(Locale.ROOT));
        }
        for (String required : GameFiles.REQUIRED) {
            if (!paths.contains(required)) {
                throw new Failure(context.getString(R.string.setup_error_not_game, required));
            }
        }
    }

    private void list(String folder, String prefix, int depth, List<Entry> out) throws IOException {
        List<Child> children = children(folder);
        if (depth == 0 && !holdsGame(children)) {
            return;  // not the game: check() says so, without a walk through the whole storage
        }
        for (Child child : children) {
            if (child.folder) {
                if (depth < MAX_DEPTH) {
                    list(child.id, prefix + child.name + "/", depth + 1, out);
                }
            } else if (!isProgram(child.name)) {
                out.add(new Entry(child.id, prefix + child.name, child.size));
            }
        }
    }

    /** Windows programs are of no use here. */
    private static boolean isProgram(String name) {
        String lower = name.toLowerCase(Locale.ROOT);
        return lower.endsWith(".exe") || lower.endsWith(".dll") || lower.endsWith(".msi");
    }

    private List<Child> children(String folder) throws IOException {
        List<Child> out = new ArrayList<>();
        Uri uri = DocumentsContract.buildChildDocumentsUriUsingTree(tree, folder);
        String[] columns = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE,
                Document.COLUMN_SIZE};
        try (Cursor cursor = resolver.query(uri, columns, null, null, null)) {
            if (cursor == null) {
                throw new IOException(folder);
            }
            while (cursor.moveToNext()) {
                Child child = new Child();
                child.id = cursor.getString(0);
                child.name = cursor.getString(1);
                child.folder = Document.MIME_TYPE_DIR.equals(cursor.getString(2));
                child.size = cursor.isNull(3) ? 0 : cursor.getLong(3);
                // The name comes from another app: it must not lead out of the folder.
                if (child.name == null || child.name.isEmpty() || child.name.contains("/") || child.name.equals(".")
                        || child.name.equals("..")) {
                    continue;
                }
                out.add(child);
            }
        }
        return out;
    }

    private long copy(Entry file, File target, long done, long total, Progress progress) throws IOException {
        File folder = target.getParentFile();
        if (!folder.isDirectory() && !folder.mkdirs()) {
            throw new IOException(folder.getPath());
        }
        byte[] buffer = new byte[256 * 1024];
        try (InputStream in = resolver.openInputStream(DocumentsContract.buildDocumentUriUsingTree(tree, file.id));
                OutputStream out = new FileOutputStream(target)) {
            if (in == null) {
                throw new IOException(file.path);
            }
            for (int n = in.read(buffer); n >= 0; n = in.read(buffer)) {
                if (Thread.interrupted()) {
                    throw new IOException("interrupted");
                }
                out.write(buffer, 0, n);
                done += n;
                progress.copied(done, total);
            }
        }
        return done;
    }
}
