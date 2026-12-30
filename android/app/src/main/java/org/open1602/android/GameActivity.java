// SPDX-License-Identifier: GPL-3.0-or-later
package org.open1602.android;

import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.Bundle;
import android.os.Process;
import android.view.HapticFeedbackConstants;
import android.view.DisplayCutout;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLSurface;

import java.io.File;
import java.io.IOException;
import java.time.LocalDate;

/** The game: SDL's activity with the engine (libmain.so). */
public class GameActivity extends SDLActivity {
    /** The engine's message that a finger counts as held (kHoldMessage in touch_input.cpp). */
    private static final int HOLD = 0x8000;
    /** Its message that the player wants to export or import savegames (kSavegamesMessage in map_viewer.cpp). */
    private static final int SAVEGAMES = 0x8001;
    private static final int REQUEST_EXPORT = 0x5A01;
    private static final int REQUEST_IMPORT = 0x5A02;

    private WifiManager.MulticastLock networkGames;

    @Override
    protected String[] getLibraries() {
        return new String[] {"SDL3", "main"};
    }

    @Override
    protected String[] getArguments() {
        File game = GameFiles.folder(this);
        return game == null ? new String[0] : new String[] {"--game-dir", game.getPath()};
    }

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        // Without it many devices drop the broadcasts by which games in the local network are found.
        WifiManager wifi = (WifiManager) getApplicationContext().getSystemService(Context.WIFI_SERVICE);
        if (wifi != null) {
            networkGames = wifi.createMulticastLock("open1602");
            networkGames.setReferenceCounted(false);
        }
    }

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        return new GameSurface(context);
    }

    /**
     * SDL's safe area leaves out the edges where the system's gestures begin as well, a finger's
     * width on both sides; the game only has to keep off the camera.
     */
    private static final class GameSurface extends SDLSurface {
        GameSurface(Context context) {
            super(context);
        }

        @Override
        public WindowInsets onApplyWindowInsets(View view, WindowInsets insets) {
            WindowInsets rest = super.onApplyWindowInsets(view, insets);
            DisplayCutout cutout = insets.getDisplayCutout();
            if (cutout == null) {
                onNativeInsetsChanged(0, 0, 0, 0);
            } else {
                onNativeInsetsChanged(cutout.getSafeInsetLeft(), cutout.getSafeInsetRight(),
                        cutout.getSafeInsetTop(), cutout.getSafeInsetBottom());
            }
            return rest;
        }
    }

    @Override
    protected boolean onUnhandledMessage(int command, Object param) {
        if (command == SAVEGAMES) {
            askForTransfer();
            return true;
        }
        if (command != HOLD) {
            return super.onUnhandledMessage(command, param);
        }
        // The short buzz of a long press; the phone's own setting for it applies.
        View view = getWindow().getDecorView();
        view.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS);
        return true;
    }

    private void askForTransfer() {
        new AlertDialog.Builder(this, android.R.style.Theme_DeviceDefault_Dialog_Alert)
                .setTitle(R.string.saves_title)
                .setItems(new CharSequence[] {getText(R.string.saves_export), getText(R.string.saves_import)},
                        (dialog, which) -> openTransfer(which == 0))
                .setNegativeButton(android.R.string.cancel, null)
                .show();
    }

    private void openTransfer(boolean export) {
        if (export && !SaveTransfer.any(this)) {
            say(getString(R.string.saves_none));
            return;
        }
        Intent intent = new Intent(export ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        if (export) {
            intent.setType("application/zip");
            intent.putExtra(Intent.EXTRA_TITLE, "Open1602 " + LocalDate.now() + ".zip");
        } else {
            intent.setType("*/*");  // no app knows the savegames' type
        }
        try {
            startActivityForResult(intent, export ? REQUEST_EXPORT : REQUEST_IMPORT);
        } catch (ActivityNotFoundException e) {
            say(getString(R.string.saves_error_picker));
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        if (request != REQUEST_EXPORT && request != REQUEST_IMPORT) {
            super.onActivityResult(request, result, data);
            return;
        }
        if (result != RESULT_OK || data == null || data.getData() == null) {
            return;
        }
        Uri file = data.getData();
        Context app = getApplicationContext();
        new Thread(() -> {
            String text;
            try {
                if (request == REQUEST_EXPORT) {
                    SaveTransfer.exportTo(app, file);
                    text = app.getString(R.string.saves_exported);
                } else {
                    // The engine tells what became of them.
                    text = SaveTransfer.importFrom(app, file) ? null : app.getString(R.string.saves_error_none);
                }
            } catch (IOException | RuntimeException e) {
                // RuntimeException: what the app behind the file throws (no permission, a card removed).
                text = app.getString(R.string.saves_error, String.valueOf(e.getMessage()));
            }
            if (text != null) {
                String message = text;
                runOnUiThread(() -> say(message));
            }
        }, "savegames").start();
    }

    private void say(String text) {
        Toast.makeText(getApplicationContext(), text, Toast.LENGTH_LONG).show();
    }

    @Override
    protected void onStart() {
        super.onStart();
        if (networkGames != null) {
            networkGames.acquire();
        }
    }

    @Override
    protected void onStop() {
        if (networkGames != null) {
            networkGames.release();
        }
        super.onStop();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();  // waits for the engine to end
        // SDL refuses to start twice in a process; the next game gets a new one.
        Process.killProcess(Process.myPid());
    }
}
