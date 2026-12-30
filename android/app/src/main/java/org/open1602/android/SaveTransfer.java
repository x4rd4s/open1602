// SPDX-License-Identifier: GPL-3.0-or-later
package org.open1602.android;

import android.content.ContentResolver;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.provider.OpenableColumns;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import java.util.zip.ZipOutputStream;

/**
 * Savegames out of the app's folder, which Android deletes with the app, and back. The export is a
 * ZIP file with the folder `saves` as every Open1602 has it. An import only unpacks into the folder
 * `incoming`; the engine finds it there, checks the savegames and gives them free slots
 * (import_saves in app_settings.hpp).
 */
final class SaveTransfer {
    private static final String ENDING = ".o1602";
    private static final String NAMES = "slots.cfg";
    /** Far more than anybody's savegames: a ZIP file must not fill the storage. */
    private static final long MAX_BYTES = 2L << 30;
    private static final int MAX_FILES = 10000;

    private SaveTransfer() {}

    private static File user(Context context) throws IOException {
        File files = context.getExternalFilesDir(null);
        if (files == null) {
            throw new IOException(context.getString(R.string.setup_error_storage));
        }
        return new File(files, "user");
    }

    private static boolean isSave(String name) {
        return name.toLowerCase(Locale.ROOT).endsWith(ENDING);
    }

    /** Whether there is a savegame to export. */
    static boolean any(Context context) {
        try {
            String[] names = new File(user(context), "saves").list((folder, name) -> isSave(name));
            return names != null && names.length > 0;
        } catch (IOException e) {
            return false;
        }
    }

    static void exportTo(Context context, Uri target) throws IOException {
        File[] files = new File(user(context), "saves").listFiles(
                (folder, name) -> isSave(name) || name.equals(NAMES));
        if (files == null) {
            throw new IOException("saves");
        }
        // "wt": a file replaced by a shorter one must not keep the rest of the old one.
        try (OutputStream out = context.getContentResolver().openOutputStream(target, "wt")) {
            if (out == null) {
                throw new IOException(String.valueOf(target.getLastPathSegment()));
            }
            ZipOutputStream zip = new ZipOutputStream(out);
            for (File file : files) {
                ZipEntry entry = new ZipEntry("saves/" + file.getName());
                entry.setTime(file.lastModified());
                zip.putNextEntry(entry);
                try (InputStream in = new FileInputStream(file)) {
                    copy(in, zip, Long.MAX_VALUE);
                }
                zip.closeEntry();
            }
            zip.finish();
        }
    }

    /** A ZIP file with savegames or a single one; false if it holds none. */
    static boolean importFrom(Context context, Uri source) throws IOException {
        File user = user(context);
        File partial = new File(user, "incoming.partial");
        File ready = new File(user, "incoming");
        GameFiles.delete(partial);
        if (!partial.mkdirs()) {
            throw new IOException(partial.getPath());
        }
        try (InputStream raw = context.getContentResolver().openInputStream(source)) {
            if (raw == null) {
                throw new IOException(String.valueOf(source.getLastPathSegment()));
            }
            BufferedInputStream in = new BufferedInputStream(raw);
            in.mark(2);
            boolean zip = in.read() == 'P' && in.read() == 'K';
            in.reset();
            int found = zip ? unpack(in, partial) : single(context, source, in, partial);
            if (found == 0) {
                return false;
            }
            GameFiles.delete(ready);
            if (!partial.renameTo(ready)) {
                throw new IOException(ready.getPath());
            }
            return true;
        } finally {
            GameFiles.delete(partial);
        }
    }

    private static int single(Context context, Uri source, InputStream in, File folder) throws IOException {
        String name = displayName(context.getContentResolver(), source);
        if (!isSave(name)) {
            return 0;
        }
        try (OutputStream out = new FileOutputStream(new File(folder, saveName(name)))) {
            copy(in, out, MAX_BYTES);
        }
        return 1;
    }

    private static int unpack(InputStream in, File folder) throws IOException {
        ZipInputStream zip = new ZipInputStream(in);
        long left = MAX_BYTES;
        int found = 0;
        int seen = 0;
        for (ZipEntry entry = zip.getNextEntry(); entry != null; entry = zip.getNextEntry()) {
            if (++seen > MAX_FILES) {
                throw new IOException("too many files");
            }
            // Only the last part of the path is used, so that no name leads out of the folder. A ZIP
            // file of the whole data folder has the player's scenarios as well, which are no savegames.
            String[] path = entry.getName().replace('\\', '/').split("/");
            String name = path.length == 0 ? "" : path[path.length - 1];
            boolean scenario = path.length > 1 && path[path.length - 2].equalsIgnoreCase("scenarios");
            boolean save = isSave(name);
            if (entry.isDirectory() || scenario || !(save || name.equals(NAMES))) {
                continue;
            }
            File file = new File(folder, save ? saveName(name) : NAMES);
            if (file.exists()) {
                continue;
            }
            try (OutputStream out = new FileOutputStream(file)) {
                left -= copy(zip, out, left);
            }
            found += save ? 1 : 0;
        }
        return found;
    }

    /** The name with the ending as the engine writes it. */
    private static String saveName(String name) {
        String plain = name.replace('/', '_').replace('\0', '_');
        return plain.substring(0, plain.length() - ENDING.length()) + ENDING;
    }

    private static String displayName(ContentResolver resolver, Uri source) {
        try (Cursor cursor = resolver.query(source, new String[] {OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && !cursor.isNull(0)) {
                return cursor.getString(0);
            }
        }
        return "";
    }

    private static long copy(InputStream in, OutputStream out, long most) throws IOException {
        byte[] buffer = new byte[256 * 1024];
        long done = 0;
        for (int n = in.read(buffer); n >= 0; n = in.read(buffer)) {
            done += n;
            if (done > most) {
                throw new IOException("too large");
            }
            out.write(buffer, 0, n);
        }
        return done;
    }
}
