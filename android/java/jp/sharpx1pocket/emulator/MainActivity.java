package jp.sharpx1pocket.emulator;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.hardware.display.DisplayManager;
import android.hardware.input.InputManager;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.text.InputType;
import android.util.AtomicFile;
import android.view.Display;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Spinner;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONException;

import java.io.File;
import java.io.IOException;
import java.text.DateFormat;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.Date;
import java.util.EnumMap;
import java.util.List;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CompletionException;
import java.util.function.Consumer;

public final class MainActivity extends Activity implements InputManager.InputDeviceListener {
    private static final int CHOOSE_FOLDER = 1;
    private static final int CHOOSE_STATE_FOLDER = 2;
    private static final String FOLDER_UNAVAILABLE = "設定したフォルダにアクセスできません。"
            + "microSDなどのストレージを確認し、フォルダを選び直してください。";
    private static final String INDEX_MISSING = "保存済みのフォルダ一覧がありません。フォルダを選び直してください。";
    private static final String FAST_DISK = "fastDisk";
    private static final String FAST_TAPE = "fastTape";
    private static final String GAME_VOLUME = "gameVolume";
    private static final int DEFAULT_GAME_VOLUME = 25;
    private static final MediaFolder.Entry EMPTY_DRIVE = new MediaFolder.Entry(null, "未装着");
    private static CompletableFuture<String> lastClose = CompletableFuture.completedFuture(null);
    private SharedPreferences settings;
    private SharedPreferences padSettings;
    private InputManager inputs;
    private AudioManager audio;
    private AudioFocusRequest audioFocus;
    private Uri tree;
    private AtomicFile mediaIndex;
    private MachineModel model;
    private MediaFolder media;
    private TextView status, bootMediaLabel;
    private Button select, boot, startupLoad, stateFolder;
    private Spinner models, roms, bootMedia, drive1;
    private CheckBox startupFastDisk, startupFastTape;
    private Emulation game;
    private AppUpdates updates;
    private Gamepad controls;
    private PadProfile padProfile;
    private PadAssignment padAssignment;
    private String padTitle;
    private int[] inputEvidence;
    private boolean initialAssistReady;
    private AlertDialog runtimeMenu, detailDialog;
    private MediaFolder.RomSet activeRom;
    private EnumMap<MediaSlot, MediaFolder.Entry> mounted;
    private boolean activeTapeBoot;
    private int request, mediaRequest;
    private boolean resumed, focusRequested, loading;
    private boolean userPaused, runtimeBusy;
    private DisplayManager thorDisplays;
    private ThorPanel thorPanel;
    private final DisplayManager.DisplayListener thorDisplayListener = new DisplayManager.DisplayListener() {
        @Override public void onDisplayAdded(int id) { updateThorPanel(); }
        @Override public void onDisplayChanged(int id) { updateThorPanel(); }
        @Override public void onDisplayRemoved(int id) { updateThorPanel(); }
    };

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        setVolumeControlStream(AudioManager.STREAM_MUSIC);
        settings = getSharedPreferences("media", MODE_PRIVATE);
        padSettings = getSharedPreferences("pad-assignments", MODE_PRIVATE);
        model = MachineModel.fromId(settings.getString("model", ""));
        inputs = getSystemService(InputManager.class);
        inputs.registerInputDeviceListener(this, null);
        if (ThorPanel.supported()) {
            thorDisplays = getSystemService(DisplayManager.class);
            thorDisplays.registerDisplayListener(thorDisplayListener, null);
        }
        audio = getSystemService(AudioManager.class);
        audioFocus = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
                .setAudioAttributes(Emulation.GAME_AUDIO).setWillPauseWhenDucked(true).setAcceptsDelayedFocusGain(true)
                .setOnAudioFocusChangeListener(change -> {
                    if (game != null) game.setSoundAllowed(canPlay() && change == AudioManager.AUDIOFOCUS_GAIN);
                }).build();
        String saved = settings.getString("folder", null);
        if (saved != null) tree = Uri.parse(saved);
        updates = new AppUpdates(this);
        showMenu();
        mediaIndex = new AtomicFile(new File(getFilesDir(), "media-index.json"));
        restoreMediaIndex();
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        resumeOrShowAssist();
        updateThorPanel();
        updates.setResumed(true);
    }

    @Override protected void onPause() {
        resumed = false;
        updates.setResumed(false);
        pausePlayback();
        dismissThorPanel();
        super.onPause();
    }

    @Override protected void onDestroy() {
        request++;
        mediaRequest++;
        updates.close();
        dismissDetail();
        closeGame();
        dismissThorPanel();
        if (thorDisplays != null) thorDisplays.unregisterDisplayListener(thorDisplayListener);
        inputs.unregisterInputDeviceListener(this);
        super.onDestroy();
    }

    @Override public void onBackPressed() {
        if (game == null) super.onBackPressed();
        else showRuntimeMenu();
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (focused && game != null) immersive(true);
        else if (controls != null) controls.clear();
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (game != null && event.getKeyCode() == KeyEvent.KEYCODE_MENU) {
            if (event.getAction() == KeyEvent.ACTION_UP) showRuntimeMenu();
            return true;
        }
        return (controls != null && (keyboardShortcut(event) || controls.key(event))) || super.dispatchKeyEvent(event);
    }

    private void showRuntimeMenu() {
        if (game == null || runtimeMenu != null || padAssignment != null) return;
        pausePlayback();
        boolean stateTitle = game.hasStateTitle();
        boolean canSave = game.canSaveState();
        String speedLabel = activeRom.model == MachineModel.X1CK ? "FDD・カセットのアクセス高速化" : "FDDのアクセス高速化";
        String[] items = {userPaused ? "再開" : "ポーズ", "リスタート", "終了",
                canSave ? "キーアサイン" : "キーアサイン（IPL起動後）",
                "FD・カセットを挿入", "FD・カセットを取り出す", speedLabel, "ROMセットを検索",
                canSave ? "ステートセーブ" : "ステートセーブ（IPL起動後）", "ステートロード"};
        ArrayAdapter<String> actions = new ArrayAdapter<String>(this, android.R.layout.simple_list_item_1, items) {
            @Override public boolean areAllItemsEnabled() { return canSave && stateTitle; }
            @Override public boolean isEnabled(int position) {
                if (position == 3 || position == 8) return canSave;
                return position != 9 || stateTitle;
            }
            @Override public View getView(int position, View convertView, ViewGroup parent) {
                TextView row = (TextView) super.getView(position, convertView, parent);
                row.setMinHeight(dp(42));
                row.setMinimumHeight(dp(42));
                row.setAlpha(isEnabled(position) ? 1f : 0.5f);
                return row;
            }
        };
        AlertDialog menu = new AlertDialog.Builder(this)
                .setTitle("X1 メニュー")
                .setAdapter(actions, null)
                .setNeutralButton("音量", null)
                .setNegativeButton("閉じる", null)
                .create();
        runtimeMenu = menu;
        menu.setOnDismissListener(dialog -> {
            if (runtimeMenu != menu) return;
            runtimeMenu = null;
            resumeOrShowAssist();
        });
        menu.show();
        menu.getButton(AlertDialog.BUTTON_NEUTRAL).setOnClickListener(view -> {
            if (!runtimeBusy) showVolumeSettings();
        });
        menu.getListView().setOnItemClickListener((parent, view, position, id) -> {
            if (runtimeBusy) return;
            if (position == 0) {
                userPaused = !userPaused;
                menu.dismiss();
            } else if (position < 3) {
                confirmSessionEnd(position == 1);
            } else if (position == 3) {
                openPadAssignment(false);
                menu.dismiss();
            } else if (position == 4 || position == 5) {
                selectMediaSlot(position == 4);
            } else if (position == 6) {
                showFastLoadSettings();
            } else if (position == 7) {
                searchRomSets();
            } else {
                selectRuntimeState(position == 8);
            }
        });
        menu.getListView().requestFocus();
        menu.getListView().setSelection(0);
    }

    private void inputAssistComplete(boolean initial, int[] result) {
        inputEvidence = result;
        if (padAssignment != null) {
            if (initial) padSettings.edit().putBoolean(padTitle + ".seen", true).apply();
            padAssignment.update(result);
        } else if (initial && !padSettings.getBoolean(padTitle + ".seen", false)) {
            initialAssistReady = true;
            if (canPlay()) openPadAssignment(true);
        } else {
            Toast.makeText(this, "観測が完了しました。キーアサインで確認できます。", Toast.LENGTH_LONG).show();
        }
    }

    private void openPadAssignment(boolean initial) {
        Emulation session = game;
        if (session == null || padAssignment != null) return;
        pausePlayback();
        boolean first = initial || initialAssistReady;
        initialAssistReady = false;
        padAssignment = new PadAssignment(this, padProfile, inputEvidence, first, session.observingInput(),
                () -> {
                    controls.clear();
                    padProfile.save(padSettings, padTitle);
                }, () -> {
                    session.observeInput();
                    padSettings.edit().putBoolean(padTitle + ".seen", true).apply();
                    inputEvidence = null;
                    userPaused = false;
                    padAssignment.dismiss();
                    Toast.makeText(this, "現在の場面を観測しています。そのまま操作してください。", Toast.LENGTH_LONG).show();
                }, () -> {
                    padAssignment = null;
                    if (game != session) return;
                    if (first) padSettings.edit().putBoolean(padTitle + ".seen", true).apply();
                    resumeOrShowAssist();
                });
        padAssignment.show();
    }

    private void resumeOrShowAssist() {
        if (!canPlay()) return;
        if (initialAssistReady) openPadAssignment(true);
        else startPlayback();
    }

    private StateStore stateStore() {
        return new StateStore(getContentResolver(), getFilesDir(), stateFolderUri());
    }

    private void selectRuntimeState(boolean save) {
        Emulation session = game;
        StateStore store = stateStore();
        awaitRuntime("ステートを検索中…", session.stateIdentity(), identity ->
                awaitRuntime("ステートを検索中…", onFiles(() -> store.list(identity)), slots ->
                        showStateSlots(save, slots, slot -> {
                            Runnable action = () -> {
                                if (save) {
                                    CompletableFuture<Void> result = session.captureState().thenCompose(payload -> onFiles(() -> {
                                        store.save(identity, slot, payload);
                                        return null;
                                    }));
                                    awaitRuntime("ステートを保存中…", result, unused -> finishRuntimeState("ステートを保存しました。"));
                                } else {
                                    CompletableFuture<Void> result = onFiles(() -> store.load(identity, slot))
                                            .thenCompose(session::restoreState);
                                    awaitRuntime("ステートを復元中…", result, unused -> finishRuntimeState("ステートを復元しました。"));
                                }
                            };
                            if (save && slot.occupied()) {
                                showDetail(new AlertDialog.Builder(this).setTitle("スロット " + (slot.number + 1))
                                        .setMessage("このスロットのステートを上書きしますか？")
                                        .setNegativeButton("キャンセル", null)
                                        .setPositiveButton("上書き", (dialog, which) -> action.run()).create());
                            } else action.run();
                        })));
    }

    private void finishRuntimeState(String message) {
        Toast.makeText(this, message, Toast.LENGTH_SHORT).show();
        runtimeMenu.dismiss();
    }

    private interface FileJob<T> { T run() throws Exception; }

    private static <T> CompletableFuture<T> onFiles(FileJob<T> job) {
        return CompletableFuture.supplyAsync(() -> {
            try {
                return job.run();
            } catch (Exception error) {
                throw new CompletionException(error);
            }
        }, DiskWorkingCopy.FILES);
    }

    private void showStateSlots(boolean save, StateStore.Slot[] slots, Consumer<StateStore.Slot> selected) {
        String[] labels = new String[slots.length];
        DateFormat dates = DateFormat.getDateTimeInstance();
        int first = -1;
        for (StateStore.Slot slot : slots) {
            String status = !slot.occupied() ? "空き" : slot.savedAt == 0 ? "読み込み不可" : dates.format(new Date(slot.savedAt));
            if (slot.savedAt != 0 && !slot.compatible) status += "（機種・ROM・メディア不一致）";
            labels[slot.number] = "スロット " + (slot.number + 1) + "　" + status;
            if (first < 0 && (save || slot.compatible)) first = slot.number;
        }
        ArrayAdapter<String> choices = new ArrayAdapter<String>(this, android.R.layout.simple_list_item_1, labels) {
            @Override public boolean areAllItemsEnabled() { return save; }
            @Override public boolean isEnabled(int position) { return save || slots[position].compatible; }
            @Override public View getView(int position, View convertView, ViewGroup parent) {
                View row = super.getView(position, convertView, parent);
                row.setAlpha(isEnabled(position) ? 1f : 0.5f);
                return row;
            }
        };
        AlertDialog dialog = new AlertDialog.Builder(this).setTitle(save ? "ステートセーブ" : "ステートロード")
                .setAdapter(choices, null).setNegativeButton("戻る", null).create();
        showDetail(dialog);
        dialog.getListView().setOnItemClickListener((parent, row, index, id) -> {
            if (!choices.isEnabled(index)) return;
            dialog.dismiss();
            selected.accept(slots[index]);
        });
        if (first >= 0) {
            dialog.getListView().requestFocus();
            dialog.getListView().setSelection(first);
        }
    }

    private void showVolumeSettings() {
        Emulation session = game;
        LinearLayout content = column();
        content.setPadding(dp(24), dp(8), dp(24), dp(8));
        TextView level = new TextView(this);
        SeekBar slider = new SeekBar(this);
        slider.setContentDescription("ゲーム音量");
        slider.setMax(100);
        slider.setKeyProgressIncrement(5);
        slider.setProgress(settings.getInt(GAME_VOLUME, DEFAULT_GAME_VOLUME));
        level.setText(slider.getProgress() + "%");
        content.addView(level);
        content.addView(slider);
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean fromUser) {
                level.setText(progress + "%");
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {}
            @Override public void onStopTrackingTouch(SeekBar bar) {}
        });
        showDetail(new AlertDialog.Builder(this).setTitle("ゲーム音量")
                .setView(content)
                .setNegativeButton("キャンセル", null)
                .setPositiveButton("適用", (dialog, which) -> {
                    if (game != session) return;
                    int volume = slider.getProgress();
                    settings.edit().putInt(GAME_VOLUME, volume).apply();
                    session.setVolume(volume);
                }).create());
        slider.requestFocus();
    }

    private void showFastLoadSettings() {
        Emulation session = game;
        boolean hasTape = activeRom.model == MachineModel.X1CK;
        String[] items = hasTape ? new String[]{"FDD", "カセット"} : new String[]{"FDD"};
        boolean[] checked = hasTape ? new boolean[]{session.isFastDisk(), session.isFastTape()}
                : new boolean[]{session.isFastDisk()};
        AlertDialog detail = new AlertDialog.Builder(this).setTitle("アクセス高速化 ON/OFF")
                .setMultiChoiceItems(items, checked, (dialog, which, enabled) -> {
                    if (game != session) return;
                    if (which == 0) session.setFastDisk(enabled);
                    else session.setFastTape(enabled);
                })
                .setPositiveButton("閉じる", null).create();
        showDetail(detail);
        detail.getListView().requestFocus();
        detail.getListView().setSelection(0);
    }

    private void confirmSessionEnd(boolean restart) {
        String action = restart ? "リスタート" : "終了";
        showDetail(new AlertDialog.Builder(this)
                .setTitle(action)
                .setMessage(restart ? "装着中のメディアでIPLから起動し直します。" : "起動画面に戻ります。")
                .setNegativeButton("キャンセル", null)
                .setPositiveButton(action, (dialog, which) -> endSession(restart))
                .create());
    }

    private void endSession(boolean restart) {
        Emulation session = game;
        CompletableFuture<Boolean> tapePresent = restart ? pausedTapePresent() : CompletableFuture.completedFuture(false);
        CompletableFuture<Boolean> saved = tapePresent.thenCompose(present -> session.flushPausedDisk().thenApply(error -> {
            if (error != null) throw new IllegalStateException(error);
            return present;
        }));
        awaitRuntime("ディスクの変更を保存中…", saved, present -> {
            if (restart && !present) mounted.remove(MediaSlot.TAPE);
            MediaFolder.RomSet rom = activeRom;
            EnumMap<MediaSlot, MediaFolder.Entry> current = mounted;
            boolean tapeBoot = present && (activeTapeBoot || !current.containsKey(MediaSlot.DRIVE0));
            closeGame();
            showMenu();
            if (restart) bootGame(rom, current, tapeBoot, false, false);
            else {
                status.setText("起動メディアを選んでください。");
                boot.requestFocus();
            }
        });
    }

    private CompletableFuture<Boolean> pausedTapePresent() {
        return mounted.containsKey(MediaSlot.TAPE) ? game.hasPausedTape() : CompletableFuture.completedFuture(false);
    }

    private void selectMediaSlot(boolean insert) {
        awaitRuntime("装着状態を確認中…", pausedTapePresent(), present -> {
            if (!present) mounted.remove(MediaSlot.TAPE);
            List<MediaSlot> slots = new ArrayList<>();
            List<String> labels = new ArrayList<>();
            for (MediaSlot slot : MediaSlot.values()) {
                if (slot == MediaSlot.TAPE && activeRom.model != MachineModel.X1CK) continue;
                MediaFolder.Entry entry = mounted.get(slot);
                if (!insert && entry == null) continue;
                slots.add(slot);
                labels.add(slot.label + "　" + (entry == null ? "未装着" : entry.label));
            }
            if (slots.isEmpty()) showRuntimeMessage("取り出せるメディアがありません。");
            else showRuntimeList(insert ? "装着先を選ぶ" : "取り出すメディアを選ぶ", labels, index -> {
                MediaSlot slot = slots.get(index);
                if (insert) selectMediaImage(slot);
                else changeMedia(slot, null);
            });
        });
    }

    private void selectMediaImage(MediaSlot slot) {
        awaitRuntime("フォルダを確認中…", runtimeMediaIndex(), found -> {
            List<MediaFolder.Entry> entries = found.mediaFor(slot);
            if (entries.isEmpty()) {
                showRuntimeMessage(slot == MediaSlot.TAPE ? "選択中のフォルダに .tap がありません。"
                        : "選択中のフォルダに2D D88・.2dがありません。");
                return;
            }
            showDetail(SearchPicker.create(this, slot.label + "に挿入", entries, entry -> entry.label,
                    entry -> changeMedia(slot, entry)));
        });
    }

    private void changeMedia(MediaSlot slot, MediaFolder.Entry entry) {
        MediaFolder.Entry previous = mounted.get(slot);
        if (entry != null && previous != null && entry.uri.equals(previous.uri)) {
            showRuntimeMessage("このメディアは装着済みです。");
            return;
        }
        CompletableFuture<Void> change = game.changeMedia(slot, entry, getContentResolver(), getFilesDir());
        awaitRuntime(entry == null ? "メディアを取り出し中…" : "メディアを読み込み中…",
                entry == null ? change : checkMediaFailure(change, tree), unused -> {
                    if (entry == null) mounted.remove(slot);
                    else mounted.put(slot, entry);
                    updateThorPanel();
                    runtimeMenu.dismiss();
                });
    }

    private static final class FolderUnavailable extends IOException {
        FolderUnavailable() { super(FOLDER_UNAVAILABLE); }
    }

    private CompletableFuture<MediaFolder> runtimeMediaIndex() {
        Uri selected = tree;
        MediaFolder index = media;
        return onFiles(() -> {
            if (!MediaFolder.isAvailable(getContentResolver(), selected)) throw new FolderUnavailable();
            return index;
        });
    }

    private <T> CompletableFuture<T> checkMediaFailure(CompletableFuture<T> result, Uri selected) {
        return result.handleAsync((value, error) -> {
            if (error == null) return value;
            if (!MediaFolder.isAvailable(getContentResolver(), selected)) {
                throw new CompletionException(new FolderUnavailable());
            }
            throw new CompletionException(errorCause(error));
        }, DiskWorkingCopy.FILES);
    }

    private static Throwable errorCause(Throwable error) {
        while (error instanceof CompletionException && error.getCause() != null) error = error.getCause();
        return error;
    }

    private void searchRomSets() {
        awaitRuntime("フォルダを確認中…", runtimeMediaIndex(), found -> {
            if (found.roms.isEmpty()) {
                showRuntimeMessage("選択中のフォルダにROMセットが見つかりません。");
                return;
            }
            showDetail(SearchPicker.create(this, "次回起動用のROMセットを選ぶ", found.roms, this::choiceLabel, rom -> {
                settings.edit().putString(rom.model.romPreference(), rom.ipl.uri.toString()).apply();
                showRuntimeMessage("次回、起動画面で " + rom.model.label + " を選んだときに使用します。");
            }));
        });
    }

    private <T> void awaitRuntime(String title, CompletableFuture<T> result, Consumer<T> success) {
        Emulation session = game;
        AlertDialog menu = runtimeMenu;
        runtimeBusy = true;
        menu.setCancelable(false);
        menu.getListView().setEnabled(false);
        menu.getButton(AlertDialog.BUTTON_NEGATIVE).setEnabled(false);
        menu.setTitle(title);
        result.whenComplete((value, error) -> runOnUiThread(() -> {
            if (game != session || runtimeMenu != menu) return;
            runtimeBusy = false;
            menu.setCancelable(true);
            menu.getListView().setEnabled(true);
            menu.getButton(AlertDialog.BUTTON_NEGATIVE).setEnabled(true);
            menu.setTitle("X1 メニュー");
            if (error == null) success.accept(value);
            else {
                Throwable cause = errorCause(error);
                if (cause instanceof FolderUnavailable) showFolderError(FOLDER_UNAVAILABLE);
                else showRuntimeMessage(cause.getMessage() == null ? "操作に失敗しました。" : cause.getMessage());
            }
        }));
    }

    private void showRuntimeList(String title, List<String> labels, Consumer<Integer> selected) {
        AlertDialog detail = new AlertDialog.Builder(this).setTitle(title)
                .setItems(labels.toArray(new String[0]), null).setNegativeButton("戻る", null).create();
        showDetail(detail);
        detail.getListView().setOnItemClickListener((parent, row, index, id) -> {
            detail.dismiss();
            selected.accept(index);
        });
        detail.getListView().requestFocus();
        detail.getListView().setSelection(0);
    }

    private void showRuntimeMessage(String message) {
        showDetail(new AlertDialog.Builder(this).setMessage(message).setPositiveButton("OK", null).create());
    }

    private void showDetail(AlertDialog detail) {
        detailDialog = detail;
        detail.setOnDismissListener(dialog -> {
            if (detailDialog == detail) detailDialog = null;
        });
        detail.show();
    }

    private void dismissDetail() {
        AlertDialog detail = detailDialog;
        detailDialog = null;
        if (detail != null) detail.dismiss();
    }

    private boolean keyboardShortcut(KeyEvent event) {
        if (event.getKeyCode() != KeyEvent.KEYCODE_BUTTON_SELECT) return false;
        if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) showKeyboard();
        return true;
    }

    private void showKeyboard() {
        Emulation session = game;
        if (session == null || runtimeMenu != null) return;
        EditText line = new EditText(this);
        line.setSingleLine(true);
        line.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                | InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS);
        line.setImeOptions(EditorInfo.IME_ACTION_DONE | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        line.setHint("半角英数・記号");
        LinearLayout entry = column();
        entry.setPadding(dp(24), 0, dp(24), 0);
        entry.addView(line);
        AlertDialog dialog = new AlertDialog.Builder(this)
                .setTitle("X1 キー入力")
                .setView(entry)
                .setNegativeButton("キャンセル", null)
                .setPositiveButton("Enter", null)
                .create();
        dialog.setOnShowListener(ignored -> {
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(view -> {
                String text = line.getText().toString();
                for (int i = 0; i < text.length(); i++) {
                    if (text.charAt(i) < 32 || text.charAt(i) > 126) {
                        line.setError("半角英数・記号で入力してください");
                        return;
                    }
                }
                dialog.dismiss();
                if (session == game) session.typeLine(text);
            });
        });
        line.setOnEditorActionListener((view, action, event) -> {
            if (action != EditorInfo.IME_ACTION_DONE) return false;
            dialog.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            return true;
        });
        line.requestFocus();
        dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_VISIBLE);
        dialog.show();
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        return (controls != null && controls.motion(event)) || super.dispatchGenericMotionEvent(event);
    }

    @Override public void onInputDeviceAdded(int id) { }
    @Override public void onInputDeviceRemoved(int id) { if (controls != null) controls.remove(id); }
    @Override public void onInputDeviceChanged(int id) { onInputDeviceRemoved(id); }

    private void chooseFolder() {
        chooseFolder(tree);
    }

    private void chooseFolder(Uri initial) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
        if (initial != null) intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, initial);
        startActivityForResult(intent, CHOOSE_FOLDER);
    }

    private Uri stateFolderUri() {
        String chosen = settings.getString("stateFolder", null);
        return chosen == null ? null : Uri.parse(chosen);
    }

    private void chooseStateFolder() {
        Uri chosen = stateFolderUri();
        showDetail(new AlertDialog.Builder(this).setTitle("ステート保存場所")
                .setMessage(chosen == null ? "アプリ内のステート用フォルダ（初期設定）"
                        : DocumentsContract.getTreeDocumentId(chosen))
                .setNegativeButton("戻る", null)
                .setNeutralButton("アプリ内に戻す", (dialog, which) -> settings.edit().remove("stateFolder").apply())
                .setPositiveButton("フォルダを選ぶ", (dialog, which) -> {
                    Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                                    | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION);
                    if (chosen != null) intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, chosen);
                    startActivityForResult(intent, CHOOSE_STATE_FOLDER);
                }).create());
    }

    @Override protected void onActivityResult(int code, int result, Intent data) {
        super.onActivityResult(code, result, data);
        if (code == AppUpdates.INSTALL_SETTINGS) {
            updates.installSettingsReturned();
            return;
        }
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        Uri chosen = data.getData();
        if (code == CHOOSE_STATE_FOLDER) {
            try {
                getContentResolver().takePersistableUriPermission(chosen,
                        Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
                settings.edit().putString("stateFolder", chosen.toString()).apply();
                Toast.makeText(this, "ステート保存場所を変更しました。", Toast.LENGTH_SHORT).show();
            } catch (SecurityException error) {
                showRuntimeMessage("ステートを書き込む権限を取得できませんでした。");
            }
            return;
        }
        if (code != CHOOSE_FOLDER) return;
        try {
            getContentResolver().takePersistableUriPermission(chosen, Intent.FLAG_GRANT_READ_URI_PERMISSION);
            scan(chosen);
        } catch (SecurityException error) {
            showFolderError("フォルダを読み取る権限を取得できませんでした。");
        }
    }

    private void showFolderError(String message) {
        showDetail(new AlertDialog.Builder(this).setMessage(message)
                .setNegativeButton("戻る", null)
                .setPositiveButton("フォルダを選び直す", (dialog, which) -> chooseFolder(null)).create());
    }

    private void restoreMediaIndex() {
        int current = ++mediaRequest;
        Uri previous = tree;
        setLoading(true, "保存済みのフォルダ一覧を確認中…");
        onFiles(() -> {
            try {
                return MediaFolder.load(mediaIndex, getContentResolver());
            } catch (IOException | JSONException invalidIndex) {
                if (previous != null && !MediaFolder.isAvailable(getContentResolver(), previous)) {
                    throw new FolderUnavailable();
                }
                throw invalidIndex;
            }
        }).whenComplete((index, error) -> runOnUiThread(() -> {
            if (current != mediaRequest) return;
            if (index != null) {
                tree = index.tree;
                media = index.folder;
            }
            if (media != null) {
                populateMedia();
                if (boot.isEnabled()) boot.requestFocus();
            } else if (tree != null) {
                String message = index != null || errorCause(error) instanceof FolderUnavailable
                        ? FOLDER_UNAVAILABLE : INDEX_MISSING;
                setLoading(false, message);
                showFolderError(message);
            } else {
                setLoading(false, "フォルダが選択されていません");
            }
        }));
    }

    private void releaseFolderPermission(Uri oldTree, Uri retained) {
        if (oldTree == null || oldTree.equals(retained) || oldTree.equals(stateFolderUri())) return;
        try {
            getContentResolver().releasePersistableUriPermission(oldTree, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        } catch (SecurityException expired) {
            // A previously selected removable volume may be absent.
        }
    }

    private void scan(Uri chosen) {
        int current = ++mediaRequest;
        String message = "指定フォルダ内をチェック中…";
        setLoading(true, message);
        AlertDialog scanDialog = new AlertDialog.Builder(this).setMessage(message).setCancelable(false).create();
        showDetail(scanDialog);
        onFiles(() -> {
            if (!MediaFolder.isAvailable(getContentResolver(), chosen)) throw new FolderUnavailable();
            return MediaFolder.scan(getContentResolver(), chosen, mediaIndex);
        }).whenComplete((found, error) -> runOnUiThread(() -> {
            if (current != mediaRequest) return;
            scanDialog.dismiss();
            if (error != null) {
                releaseFolderPermission(chosen, tree);
                String failure = errorCause(error) instanceof FolderUnavailable ? FOLDER_UNAVAILABLE
                        : "フォルダ一覧を更新できませんでした。フォルダを選び直してください。";
                setLoading(false, failure);
                showFolderError(failure);
                return;
            }
            Uri oldTree = tree;
            tree = chosen;
            settings.edit().putString("folder", chosen.toString()).apply();
            releaseFolderPermission(oldTree, chosen);
            media = found;
            populateMedia();
            if (game == null && boot.isEnabled()) boot.requestFocus();
        }));
    }

    private void bootGame(boolean loadState) {
        if (loading || media == null) return;
        MediaFolder.RomSet rom = (MediaFolder.RomSet) roms.getSelectedItem();
        if (rom == null || rom.model != model) return;
        EnumMap<MediaSlot, MediaFolder.Entry> selected = selectedStartupMedia();
        boolean tapeBoot = selected.containsKey(MediaSlot.TAPE);
        if (!tapeBoot && !selected.containsKey(MediaSlot.DRIVE0)) return;
        bootGame(rom, selected, tapeBoot, true, loadState);
    }

    private EnumMap<MediaSlot, MediaFolder.Entry> selectedStartupMedia() {
        MediaFolder.Entry primary = (MediaFolder.Entry) bootMedia.getSelectedItem();
        MediaFolder.Entry disk1 = (MediaFolder.Entry) drive1.getSelectedItem();
        EnumMap<MediaSlot, MediaFolder.Entry> selected = new EnumMap<>(MediaSlot.class);
        if (primary != null) selected.put(primary.isTape() ? MediaSlot.TAPE : MediaSlot.DRIVE0, primary);
        if (disk1 != null && disk1.uri != null) selected.put(MediaSlot.DRIVE1, disk1);
        return selected;
    }

    private void rememberBoot(MediaFolder.RomSet rom, EnumMap<MediaSlot, MediaFolder.Entry> selected, boolean tapeBoot) {
        MediaFolder.Entry primary = selected.get(tapeBoot ? MediaSlot.TAPE : MediaSlot.DRIVE0);
        MediaFolder.Entry disk1 = selected.get(MediaSlot.DRIVE1);
        SharedPreferences.Editor selection = settings.edit().putString(rom.model.romPreference(), rom.ipl.uri.toString());
        if (tapeBoot) selection.putString("x1ckTape", primary.uri.toString());
        else {
            selection.putString("disk", primary.uri.toString());
            if (rom.model == MachineModel.X1CK) selection.remove("x1ckTape");
        }
        String drive1Preference = rom.model.drive1Preference();
        if (disk1 != null) selection.putString(drive1Preference, disk1.uri.toString());
        else selection.remove(drive1Preference);
        selection.apply();
    }

    private final class BootData {
        final MediaFolder.RomSet rom;
        final EnumMap<MediaSlot, MediaFolder.Entry> selected;
        final boolean tapeBoot;
        final byte[] ipl, font, font16, kanji, level2;
        final MediaSlot.Image disk0, disk1, tape;
        final StateStore.Identity identity;

        BootData(MediaFolder.RomSet rom, EnumMap<MediaSlot, MediaFolder.Entry> selected, boolean tapeBoot) throws IOException {
            this.rom = rom;
            this.selected = selected;
            this.tapeBoot = tapeBoot;
            ipl = rom.ipl.read(getContentResolver(), rom.model.iplBytes, true);
            font = rom.font.read(getContentResolver(), 2048, true);
            font16 = rom.font16 == null ? null : rom.font16.read(getContentResolver(), 4096, true);
            kanji = rom.readKanji(getContentResolver());
            level2 = rom.readKanjiLevel2(getContentResolver());
            disk0 = MediaSlot.DRIVE0.readOriginal(getContentResolver(), selected.get(MediaSlot.DRIVE0));
            disk1 = MediaSlot.DRIVE1.readOriginal(getContentResolver(), selected.get(MediaSlot.DRIVE1));
            tape = MediaSlot.TAPE.readOriginal(getContentResolver(), selected.get(MediaSlot.TAPE));
            identity = new StateStore.Identity(rom.model, tapeBoot ? tape.fingerprint : disk0.fingerprint,
                    StateStore.fingerprint(ipl, font, font16, kanji, level2),
                    new String[]{disk0.fingerprint, disk1.fingerprint, tape.fingerprint});
        }
    }

    private void bootGame(MediaFolder.RomSet rom, EnumMap<MediaSlot, MediaFolder.Entry> selected, boolean tapeBoot,
                          boolean remember, boolean loadState) {
        int current = ++request;
        setLoading(true, "ROMと起動メディアを読み込み中…");
        Uri folder = tree;
        lastClose.thenCompose(error -> checkMediaFailure(onFiles(() -> new BootData(rom, selected, tapeBoot)), folder))
                .whenComplete((data, error) -> runOnUiThread(() -> {
                    if (current != request) return;
                    if (error != null) startupError(error);
                    else if (loadState) selectStartupState(data, current);
                    else launchPrepared(data, remember, null, current);
                }));
    }

    private void selectStartupState(BootData data, int current) {
        StateStore store = stateStore();
        onFiles(() -> store.list(data.identity)).whenComplete((slots, error) -> runOnUiThread(() -> {
            if (current != request) return;
            if (error != null) startupError(error);
            else {
                setLoading(false, "復元するステートを選んでください。");
                showStateSlots(false, slots, slot -> {
                    setLoading(true, "ステートを読み込み中…");
                    onFiles(() -> store.load(data.identity, slot)).whenComplete((state, loadError) -> runOnUiThread(() -> {
                        if (current != request) return;
                        if (loadError != null) startupError(loadError);
                        else launchPrepared(data, true, state, current);
                    }));
                });
            }
        }));
    }

    private void startupError(Throwable error) {
        Throwable cause = errorCause(error);
        if (cause instanceof FolderUnavailable) {
            setLoading(false, FOLDER_UNAVAILABLE);
            showFolderError(FOLDER_UNAVAILABLE);
        } else {
            setLoading(false, "読み込みに失敗しました。" + cause.getMessage());
        }
    }

    private void launchPrepared(BootData data, boolean remember, byte[] state, int current) {
        MediaFolder.Entry secondary = data.selected.get(MediaSlot.DRIVE1);
        onFiles(() -> secondary != null && data.rom.model == MachineModel.X1CK
                ? data.disk1.openCopy(getFilesDir(), secondary) : data.disk1).whenComplete((disk1, error) -> runOnUiThread(() -> {
            if (current != request) {
                if (disk1 != null && disk1.copy != null) DiskWorkingCopy.FILES.execute(disk1.copy::release);
                return;
            }
            if (error != null) {
                startupError(error);
                return;
            }
            if (remember) rememberBoot(data.rom, data.selected, data.tapeBoot);
            loading = false;
            activeRom = data.rom;
            activeTapeBoot = data.tapeBoot;
            mounted = data.selected;
            play(data, disk1, state, current);
        }));
    }

    private void play(BootData data, MediaSlot.Image disk1, byte[] state, int current) {
        MachineModel model = data.rom.model;
        padTitle = PadProfile.title(model, data.identity.title);
        padProfile = new PadProfile(padSettings, padTitle, settings.getBoolean("swap", false));
        boolean autoAssist = state == null && !padSettings.getBoolean(padTitle + ".seen", false);
        DisplayView view = new DisplayView(this, model);
        view.setOnClickListener(ignored -> showKeyboard());
        game = new Emulation(view, model, data.ipl, data.font, data.font16, data.kanji, data.level2, data.disk0, disk1, data.tape,
                data.tapeBoot, data.identity.rom, state, error -> runOnUiThread(() -> {
            if (current != request || game == null) return;
            closeGame();
            showMenu();
            status.setText("起動に失敗しました。" + error);
        }), error -> runOnUiThread(() -> {
            if (current == request && game != null) Toast.makeText(this, error, Toast.LENGTH_LONG).show();
        }), autoAssist, (initial, result) -> runOnUiThread(() -> {
            if (current == request && game != null) inputAssistComplete(initial, result);
        }), thorDisplays == null ? null : () -> runOnUiThread(() -> {
            if (current == request && game != null) updateThorPanel();
        }));
        game.setFastDisk(settings.getBoolean(FAST_DISK, true));
        game.setFastTape(model == MachineModel.X1CK && settings.getBoolean(FAST_TAPE, true));
        game.setVolume(settings.getInt(GAME_VOLUME, DEFAULT_GAME_VOLUME));
        controls = new Gamepad(game, model == MachineModel.TURBO30, padProfile);
        FrameLayout screen = new FrameLayout(this);
        screen.addView(view, new FrameLayout.LayoutParams(-1, -1));
        Button menuButton = new Button(this);
        menuButton.setText("☰");
        menuButton.setTextSize(24);
        menuButton.setPadding(0, 0, 0, 0);
        menuButton.setContentDescription("X1 メニューを開く");
        menuButton.setOnClickListener(ignored -> showRuntimeMenu());
        FrameLayout.LayoutParams menuPosition = new FrameLayout.LayoutParams(dp(48), dp(48), Gravity.TOP | Gravity.LEFT);
        menuPosition.setMargins(dp(8), dp(8), 0, 0);
        screen.addView(menuButton, menuPosition);
        updates.hide();
        setContentView(screen);
        view.requestFocus();
        immersive(true);
        game.launch();
        if (canPlay()) startPlayback();
    }

    private boolean canPlay() {
        return resumed && game != null && runtimeMenu == null && padAssignment == null && !userPaused;
    }

    private void startPlayback() {
        int result = audio.requestAudioFocus(audioFocus);
        focusRequested = result != AudioManager.AUDIOFOCUS_REQUEST_FAILED;
        game.setSoundAllowed(result == AudioManager.AUDIOFOCUS_REQUEST_GRANTED);
        game.setPlaying(true);
        updateThorPanel();
    }

    private void pausePlayback() {
        if (thorPanel != null) thorPanel.setKeysEnabled(false);
        if (game != null) {
            controls.clear();
            game.setPlaying(false);
            game.setSoundAllowed(false);
        }
        if (focusRequested) {
            audio.abandonAudioFocusRequest(audioFocus);
            focusRequested = false;
        }
    }

    private void closeGame() {
        if (game == null) return;
        pausePlayback();
        lastClose = game.close();
        controls = null;
        game = null;
        if (padAssignment != null) padAssignment.dismiss();
        padProfile = null;
        padTitle = null;
        inputEvidence = null;
        initialAssistReady = false;
        activeRom = null;
        mounted = null;
        userPaused = false;
        runtimeBusy = false;
        dismissDetail();
        AlertDialog menu = runtimeMenu;
        runtimeMenu = null;
        if (menu != null) menu.dismiss();
    }

    private void updateThorPanel() {
        if (thorDisplays == null) return;
        boolean onUpperScreen = getWindowManager().getDefaultDisplay().getDisplayId() == Display.DEFAULT_DISPLAY;
        Display lower = resumed && onUpperScreen ? ThorPanel.lowerDisplay(thorDisplays) : null;
        if (thorPanel != null && (lower == null || thorPanel.getDisplay().getDisplayId() != lower.getDisplayId())) {
            dismissThorPanel();
        }
        if (lower == null) return;
        if (thorPanel == null) {
            ThorPanel panel = new ThorPanel(this, lower, (code, down) -> {
                if (controls != null && (!down || canPlay())) controls.quickKey(code, down);
            });
            panel.setOnDismissListener(dialog -> {
                if (thorPanel == panel) thorPanel = null;
            });
            try {
                panel.show();
                thorPanel = panel;
            } catch (WindowManager.InvalidDisplayException ignored) {
                // The lower screen can be switched off while a presentation is being created.
                return;
            }
        }
        if (game == null) thorPanel.showStartup(model, selectedStartupMedia());
        else thorPanel.showSession(activeRom.model, mounted, game.isTapeMounted(), canPlay());
    }

    private void dismissThorPanel() {
        ThorPanel panel = thorPanel;
        thorPanel = null;
        if (panel != null) panel.dismiss();
    }

    private void immersive(boolean active) {
        getWindow().getDecorView().setSystemUiVisibility(active ? View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY : 0);
    }

    private void showMenu() {
        immersive(false);
        LinearLayout screen = new LinearLayout(this);
        screen.setOrientation(LinearLayout.HORIZONTAL);
        screen.setBackgroundColor(Color.rgb(19, 23, 29));
        screen.setPadding(dp(24), dp(18), dp(24), dp(18));
        LinearLayout intro = column();
        intro.setPadding(0, 0, dp(20), 0);
        screen.addView(intro, new LinearLayout.LayoutParams(0, -1, 1));
        TextView title = text(getApplicationInfo().loadLabel(getPackageManager()).toString(), 28);
        title.setTypeface(null, Typeface.BOLD);
        Drawable titleIcon = getDrawable(R.drawable.x1e_computer);
        titleIcon.setBounds(0, 0, dp(44), dp(34));
        title.setCompoundDrawablesRelative(null, null, titleIcon, null);
        title.setCompoundDrawablePadding(dp(8));
        intro.addView(title, new LinearLayout.LayoutParams(-2, -2));
        select = new Button(this);
        select.setText("フォルダの場所");
        select.setOnClickListener(view -> chooseFolder());
        intro.addView(select);
        stateFolder = new Button(this);
        stateFolder.setText("ステート保存場所");
        stateFolder.setOnClickListener(view -> chooseStateFolder());
        intro.addView(stateFolder);
        Button update = new Button(this);
        intro.addView(update);
        updates.show(update);
        TextView help = text("ROMとメディア（D88・.2d・X1Ck用.tap）を置いたフォルダを選択してください。"
                + "\n\nBASICの入力は画面をタップ、またはSELECTを押します。", 15);
        help.setPadding(0, dp(12), 0, 0);
        intro.addView(help);
        addInstalledVersion(intro);
        LinearLayout form = column();
        screen.addView(form, new LinearLayout.LayoutParams(0, -2, 2));
        status = text("フォルダが選択されていません", 14);
        form.addView(status);
        models = addPicker(form, text("機種", 14), false);
        roms = addPicker(form, text("ROMセット", 14), true);
        bootMediaLabel = text("", 14);
        bootMedia = addPicker(form, bootMediaLabel, true);
        drive1 = addPicker(form, text("ドライブ1（任意）", 14), true);
        if (thorDisplays != null) {
            AdapterView.OnItemSelectedListener updateMedia = new AdapterView.OnItemSelectedListener() {
                @Override public void onItemSelected(AdapterView<?> parent, View view, int index, long id) {
                    updateThorPanel();
                }
                @Override public void onNothingSelected(AdapterView<?> parent) { updateThorPanel(); }
            };
            bootMedia.setOnItemSelectedListener(updateMedia);
            drive1.setOnItemSelectedListener(updateMedia);
        }
        LinearLayout options = new LinearLayout(this);
        options.setOrientation(LinearLayout.HORIZONTAL);
        startupFastDisk = addStartupFastLoadOption(options, "FDを高速読み込み", FAST_DISK);
        startupFastTape = addStartupFastLoadOption(options, "カセットを高速読み込み", FAST_TAPE);
        form.addView(options);
        boot = new Button(this);
        boot.setText("IPLから起動");
        boot.setOnClickListener(view -> bootGame(false));
        startupLoad = new Button(this);
        startupLoad.setText("ステートロード");
        startupLoad.setOnClickListener(view -> bootGame(true));
        LinearLayout launch = new LinearLayout(this);
        launch.addView(boot, new LinearLayout.LayoutParams(0, -2, 1));
        launch.addView(startupLoad, new LinearLayout.LayoutParams(0, -2, 1));
        form.addView(launch);
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.addView(screen);
        setContentView(scroll);
        fill(models, Arrays.asList(MachineModel.values()), model.ordinal());
        models.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override public void onItemSelected(AdapterView<?> parent, View view, int index, long id) {
                MachineModel chosen = (MachineModel) parent.getItemAtPosition(index);
                if (chosen == model) return;
                model = chosen;
                settings.edit().putString("model", model.id).apply();
                if (!loading && media != null) populateMedia();
                else setLoading(loading, status.getText().toString());
            }
            @Override public void onNothingSelected(AdapterView<?> parent) { }
        });
        if (media != null) populateMedia();
        else setLoading(false, "フォルダが選択されていません");
    }

    private void addInstalledVersion(LinearLayout intro) {
        PackageInfo installed;
        try {
            installed = getPackageManager().getPackageInfo(getPackageName(), 0);
        } catch (PackageManager.NameNotFoundException ignored) {
            return;
        }
        long code = UpdateRelease.versionCode(installed);
        TextView version = text("v" + installed.versionName + " · versionCode " + code, 12);
        version.setTextColor(Color.rgb(173, 184, 196));
        version.setPadding(0, dp(12), 0, 0);
        intro.addView(new View(this), new LinearLayout.LayoutParams(0, 0, 1));
        intro.addView(version, new LinearLayout.LayoutParams(-1, -2));
    }

    private LinearLayout column() {
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        return layout;
    }

    private TextView text(String value, int size) {
        TextView text = new TextView(this);
        text.setText(value);
        text.setTextSize(size);
        text.setTextColor(Color.rgb(228, 233, 239));
        return text;
    }

    private Spinner addPicker(LinearLayout form, TextView label, boolean searchable) {
        label.setPadding(0, dp(6), 0, 0);
        Spinner picker = searchable ? new Spinner(this, Spinner.MODE_DIALOG) {
            @Override public boolean performClick() {
                if (isEnabled() && getCount() != 0) showStartupSearch(this, label.getText().toString());
                return true;
            }
        } : new Spinner(this, Spinner.MODE_DROPDOWN);
        picker.setId(View.generateViewId());
        label.setLabelFor(picker.getId());
        form.addView(label);
        form.addView(picker, new LinearLayout.LayoutParams(-1, dp(42)));
        return picker;
    }

    private void showStartupSearch(Spinner picker, String title) {
        List<Integer> positions = new ArrayList<>(picker.getCount());
        for (int i = 0; i < picker.getCount(); i++) positions.add(i);
        showDetail(SearchPicker.create(this, title, positions,
                index -> choiceLabel(picker.getItemAtPosition(index)), index -> picker.setSelection(index)));
    }

    private String choiceLabel(Object candidate) {
        if (candidate instanceof MediaFolder.RomSet) {
            MediaFolder.RomSet rom = (MediaFolder.RomSet) candidate;
            return rom.model.label + "　" + rom;
        }
        return candidate.toString();
    }

    private <T> void fill(Spinner picker, List<T> values, int index) {
        ArrayAdapter<T> adapter = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, values);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        picker.setAdapter(adapter);
        if (index >= 0) picker.setSelection(index);
    }

    private void populateMedia() {
        List<MediaFolder.Entry> bootChoices = media.bootMediaFor(model);
        int selectedBoot = 0;
        int selectedDisk1 = 0;
        String previousDisk = settings.getString("disk", "");
        String previousTape = model == MachineModel.X1CK ? settings.getString("x1ckTape", "") : "";
        String previousDisk1 = settings.getString(model.drive1Preference(), "");
        for (int i = 0; i < bootChoices.size(); i++) {
            String uri = bootChoices.get(i).uri.toString();
            if (uri.equals(previousTape)) {
                selectedBoot = i;
                break;
            }
            if (uri.equals(previousDisk)) selectedBoot = i;
        }
        for (int i = 0; i < media.disks.size(); i++) {
            if (media.disks.get(i).uri.toString().equals(previousDisk1)) selectedDisk1 = i + 1;
        }
        fill(bootMedia, bootChoices, selectedBoot);
        List<MediaFolder.Entry> optionalDisks = new ArrayList<>();
        optionalDisks.add(EMPTY_DRIVE);
        optionalDisks.addAll(media.disks);
        fill(drive1, optionalDisks, selectedDisk1);
        List<MediaFolder.RomSet> matching = media.romsFor(model);
        String previousRom = settings.getString(model.romPreference(), "");
        int selectedRom = -1;
        for (int i = 0; i < matching.size(); i++) {
            if (matching.get(i).ipl.uri.toString().equals(previousRom)) selectedRom = i;
        }
        fill(roms, matching, selectedRom);
        setLoading(false, matching.isEmpty() ? "この機種のROMセットが見つかりません。"
                + model.iplName + " と FNT0808.x1 を同じフォルダに置いてください。"
                : bootChoices.isEmpty() ? "フォルダ内に起動メディアが見つかりません" : "保存済みのフォルダ一覧を使用しています");
    }

    private void setLoading(boolean busy, String message) {
        loading = busy;
        status.setText(message);
        select.setEnabled(!busy);
        stateFolder.setEnabled(!busy);
        models.setEnabled(!busy);
        roms.setEnabled(!busy && media != null && roms.getCount() != 0);
        bootMediaLabel.setText(model == MachineModel.X1CK ? "起動メディア（ディスク／テープ）" : "ドライブ0（起動ディスク）");
        bootMedia.setEnabled(!busy && media != null && bootMedia.getCount() != 0);
        drive1.setEnabled(!busy && media != null && !media.disks.isEmpty());
        startupFastDisk.setEnabled(!busy);
        startupFastTape.setEnabled(!busy && model == MachineModel.X1CK);
        boot.setEnabled(roms.isEnabled() && bootMedia.isEnabled());
        startupLoad.setEnabled(boot.isEnabled());
        updateThorPanel();
    }

    private CheckBox addStartupFastLoadOption(LinearLayout options, String label, String preference) {
        CheckBox option = new CheckBox(this);
        option.setText(label);
        option.setChecked(settings.getBoolean(preference, true));
        option.setOnCheckedChangeListener((view, checked) -> settings.edit().putBoolean(preference, checked).apply());
        options.addView(option);
        return option;
    }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }
}
