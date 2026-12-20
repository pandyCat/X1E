package jp.sharpx1pocket.emulator;

import android.app.AlertDialog;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInstaller;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ResultReceiver;
import android.provider.Settings;
import android.util.Log;
import android.widget.Button;

import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InterruptedIOException;
import java.io.OutputStream;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class AppUpdates {
    static final int INSTALL_SETTINGS = 3;
    private static final String RESULT = "result";
    private static final String TAG = "X1EUpdate";
    private final MainActivity activity;
    private final PackageInstaller installer;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private Button button;
    private UpdateRelease release;
    private Intent confirmation;
    private PendingIntent statusCallback;
    private String label = "更新を確認";
    private int sessionId = -1;
    private boolean checked, busy, resumed, committed, closed;

    AppUpdates(MainActivity activity) {
        this.activity = activity;
        installer = activity.getPackageManager().getPackageInstaller();
    }

    void show(Button view) {
        button = view;
        button.setOnClickListener(v -> {
            if (sessionId != -1) commit();
            else if (release != null) showUpdate();
            else check();
        });
        if (!checked) check();
        else render();
        confirmIfVisible();
    }

    void hide() {
        button = null;
    }

    void setResumed(boolean resumed) {
        this.resumed = resumed;
        confirmIfVisible();
    }

    void close() {
        closed = true;
        worker.shutdownNow();
        if (sessionId != -1 && (!committed || confirmation != null)) abandon(sessionId);
        if (statusCallback != null) statusCallback.cancel();
    }

    private void check() {
        checked = true;
        setStatus("更新を確認中…", true);
        worker.execute(() -> {
            try {
                UpdateRelease latest = UpdateRelease.check(activity.getApplicationContext());
                activity.runOnUiThread(() -> {
                    if (closed) return;
                    release = latest;
                    setStatus(latest == null ? "更新なし · 再確認" : "更新あり · " + latest.tag, false);
                });
            } catch (Exception error) {
                fail("更新の確認に失敗 · 再試行", error);
            }
        });
    }

    private void showUpdate() {
        boolean allowed = canInstall();
        new AlertDialog.Builder(activity)
                .setTitle("X1E " + release.tag)
                .setMessage(allowed ? "新版をダウンロードして上書きインストールします。"
                        : "更新するには、Androidの設定でX1Eからのアプリのインストールを許可してください。")
                .setNegativeButton("キャンセル", null)
                .setPositiveButton(allowed ? "ダウンロード" : "設定を開く", (dialog, which) -> {
                    if (allowed) download();
                    else openInstallSettings();
                }).show();
    }

    private boolean canInstall() {
        return activity.getPackageManager().canRequestPackageInstalls();
    }

    private void openInstallSettings() {
        try {
            Intent settings = new Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                    Uri.fromParts("package", activity.getPackageName(), null));
            activity.startActivityForResult(settings, INSTALL_SETTINGS);
        } catch (RuntimeException error) {
            fail("インストール設定を開けません", error);
        }
    }

    void installSettingsReturned() {
        if (!closed && !busy && release != null && button != null && canInstall()) download();
    }

    private void download() {
        UpdateRelease selected = release;
        Context context = activity.getApplicationContext();
        setStatus("更新をダウンロード中…", true);
        worker.execute(() -> {
            try {
                int prepared = prepareSession(selected, context);
                activity.runOnUiThread(() -> {
                    if (closed) {
                        abandon(prepared);
                        return;
                    }
                    sessionId = prepared;
                    setStatus("更新をインストール", false);
                    if (resumed && button != null) commit();
                });
            } catch (Exception error) {
                fail("更新の取得に失敗 · 再試行", error);
            }
        });
    }

    private int prepareSession(UpdateRelease selected, Context context) throws Exception {
        File apk = File.createTempFile("x1e-update-", ".apk", context.getCacheDir());
        int prepared = -1;
        try {
            selected.download(context, apk);
            PackageInstaller.SessionParams params =
                    new PackageInstaller.SessionParams(PackageInstaller.SessionParams.MODE_FULL_INSTALL);
            params.setAppPackageName(context.getPackageName());
            params.setSize(apk.length());
            if (Build.VERSION.SDK_INT >= 31) params.setRequireUserAction(PackageInstaller.SessionParams.USER_ACTION_REQUIRED);
            prepared = installer.createSession(params);
            try (PackageInstaller.Session session = installer.openSession(prepared);
                 OutputStream output = session.openWrite("base.apk", 0, apk.length());
                 FileInputStream input = new FileInputStream(apk)) {
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (Thread.currentThread().isInterrupted()) throw new InterruptedIOException();
                    output.write(buffer, 0, count);
                }
                session.fsync(output);
            }
            return prepared;
        } catch (Exception error) {
            if (prepared != -1) abandon(prepared);
            throw error;
        } finally {
            if (!apk.delete()) Log.w(TAG, "Could not remove the staged APK");
        }
    }

    private void commit() {
        setStatus("インストールを確認中…", true);
        ResultReceiver result = new ResultReceiver(new Handler(Looper.getMainLooper())) {
            @Override protected void onReceiveResult(int status, Bundle data) {
                if (!closed) onInstallResult(status, data);
            }
        };
        Intent callback = new Intent(activity, InstallResult.class).putExtra(RESULT, result);
        int flags = PendingIntent.FLAG_UPDATE_CURRENT;
        if (Build.VERSION.SDK_INT >= 31) flags |= PendingIntent.FLAG_MUTABLE;
        statusCallback = PendingIntent.getBroadcast(activity, sessionId, callback, flags);
        try (PackageInstaller.Session session = installer.openSession(sessionId)) {
            session.commit(statusCallback.getIntentSender());
            committed = true;
        } catch (IOException | RuntimeException error) {
            abandon(sessionId);
            resetInstallation();
            fail("インストールを開始できません · 再試行", error);
        }
    }

    @SuppressWarnings("deprecation")
    private void onInstallResult(int status, Bundle data) {
        if (status == PackageInstaller.STATUS_PENDING_USER_ACTION) {
            confirmation = data.getParcelable(Intent.EXTRA_INTENT);
            if (confirmation != null) {
                confirmIfVisible();
                return;
            }
            abandon(sessionId);
        }
        resetInstallation();
        if (status == PackageInstaller.STATUS_SUCCESS) {
            release = null;
            setStatus("更新をインストールしました", false);
        } else if (status == PackageInstaller.STATUS_FAILURE_ABORTED) {
            setStatus("更新を中止しました · 再試行", false);
        } else {
            Log.w(TAG, data.getString(PackageInstaller.EXTRA_STATUS_MESSAGE, "Installation failed"));
            setStatus("インストールに失敗 · 再試行", false);
        }
    }

    private void confirmIfVisible() {
        if (!resumed || button == null || confirmation == null) return;
        Intent intent = confirmation;
        confirmation = null;
        try {
            activity.startActivity(intent);
        } catch (RuntimeException error) {
            abandon(sessionId);
            resetInstallation();
            fail("インストール画面を開けません · 再試行", error);
        }
    }

    private void resetInstallation() {
        if (statusCallback != null) statusCallback.cancel();
        statusCallback = null;
        sessionId = -1;
        committed = false;
        confirmation = null;
    }

    private void fail(String message, Exception error) {
        Log.w(TAG, message, error);
        activity.runOnUiThread(() -> {
            if (closed) return;
            release = null;
            setStatus(message, false);
        });
    }

    private void abandon(int id) {
        try {
            installer.abandonSession(id);
        } catch (IllegalArgumentException | SecurityException error) {
            Log.d(TAG, "Install session is no longer available", error);
        }
    }

    private void setStatus(String label, boolean busy) {
        this.label = label;
        this.busy = busy;
        render();
    }

    private void render() {
        if (button == null) return;
        button.setText(label);
        button.setEnabled(!busy);
    }

    public static final class InstallResult extends BroadcastReceiver {
        @SuppressWarnings("deprecation")
        @Override public void onReceive(Context context, Intent intent) {
            ResultReceiver receiver = intent.getParcelableExtra(RESULT);
            if (receiver != null) {
                receiver.send(intent.getIntExtra(PackageInstaller.EXTRA_STATUS, PackageInstaller.STATUS_FAILURE),
                        intent.getExtras());
            }
        }
    }
}
