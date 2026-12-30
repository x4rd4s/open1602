// SPDX-License-Identifier: GPL-3.0-or-later
package org.open1602.android;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.ProgressBar;
import android.widget.TextView;

/**
 * The start: goes straight to the game once its files are there, otherwise asks for them. The app's
 * shortcut "Game files" stays here to replace them.
 */
public class SetupActivity extends Activity {
    private static final String ACTION_GAME_FILES = "org.open1602.android.GAME_FILES";
    private static final int REQUEST_FOLDER = 1;

    private TextView message;
    private ProgressBar progress;
    private Button choose;
    private Button play;
    private Thread copying;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (!isTaskRoot() && Intent.ACTION_MAIN.equals(getIntent().getAction())) {
            // The app's icon while the game runs: when the installer started the app, Android puts a
            // second start above the game instead of showing it.
            finish();
            return;
        }
        boolean installed = GameFiles.installed(this);
        if (installed && !ACTION_GAME_FILES.equals(getIntent().getAction())) {
            startGame();
            return;
        }
        setContentView(R.layout.setup);
        message = findViewById(R.id.message);
        progress = findViewById(R.id.progress);
        choose = findViewById(R.id.choose);
        play = findViewById(R.id.play);
        choose.setOnClickListener(v -> chooseFolder());
        play.setOnClickListener(v -> startGame());
        message.setText(installed ? R.string.setup_replace : R.string.setup_intro);
        play.setVisibility(installed ? View.VISIBLE : View.GONE);
    }

    @Override
    protected void onDestroy() {
        if (copying != null) {
            copying.interrupt();
        }
        super.onDestroy();
    }

    private void startGame() {
        startActivity(new Intent(this, GameActivity.class));
        finish();
    }

    private void chooseFolder() {
        try {
            startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), REQUEST_FOLDER);
        } catch (ActivityNotFoundException e) {
            message.setText(R.string.setup_error_picker);
        }
    }

    @Override
    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == REQUEST_FOLDER && result == RESULT_OK && data != null && data.getData() != null
                && copying == null) {
            copy(data.getData());
        }
    }

    private void copy(Uri tree) {
        choose.setEnabled(false);
        play.setVisibility(View.GONE);
        progress.setIndeterminate(true);
        progress.setVisibility(View.VISIBLE);
        message.setText(R.string.setup_scanning);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        GameImport job = new GameImport(getApplicationContext(), tree);
        copying = new Thread(() -> {
            String error = null;
            try {
                job.run(this::showProgress);
            } catch (GameImport.Failure e) {
                error = e.getMessage();
            }
            String failed = error;
            runOnUiThread(() -> copied(failed));
        }, "game import");
        copying.start();
    }

    private int shown = -1;  // the import's thread only

    private void showProgress(long bytes, long total) {
        int part = total > 0 ? (int) Math.min(1000, bytes * 1000 / total) : 0;
        if (part == shown) {
            return;
        }
        shown = part;
        runOnUiThread(() -> {
            progress.setIndeterminate(false);
            progress.setProgress(part);
            message.setText(getString(R.string.setup_copying, bytes >> 20, total >> 20));
        });
    }

    private void copied(String error) {
        copying = null;
        if (isDestroyed()) {
            return;
        }
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (error == null) {
            startGame();
            return;
        }
        progress.setVisibility(View.INVISIBLE);
        choose.setEnabled(true);
        play.setVisibility(GameFiles.installed(this) ? View.VISIBLE : View.GONE);
        message.setText(error);
    }
}
