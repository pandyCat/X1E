package jp.sharpx1pocket.emulator;

import android.app.Activity;
import android.app.AlertDialog;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Set;
import java.util.function.IntConsumer;

final class PadAssignment {
    private static final int[] GAME_KEYS = {'C', 'X', 'Z', 'D', 'A', 'E', 'W', 'Q',
            PadProfile.KEYPAD + '3', PadProfile.KEYPAD + '6', PadProfile.KEYPAD + '9', PadProfile.KEYPAD + '2',
            PadProfile.KEYPAD + '8', PadProfile.KEYPAD + '1', PadProfile.KEYPAD + '4', PadProfile.KEYPAD + '7',
            '\r', ' ', '\t', PadProfile.KEYPAD + '*', PadProfile.KEYPAD + '+', PadProfile.KEYPAD + '-',
            PadProfile.KEYPAD + '/', 27};
    private final Activity activity;
    private final PadProfile profile;
    private final Runnable changed, observe;
    private final LinearLayout content;
    private final AlertDialog dialog;
    private AlertDialog picker;
    private int[] result;
    private boolean observing;

    PadAssignment(Activity activity, PadProfile profile, int[] result, boolean initial, boolean observing,
                  Runnable changed, Runnable observe, Runnable closed) {
        this.activity = activity;
        this.profile = profile;
        this.result = result;
        this.observing = observing;
        this.changed = changed;
        this.observe = observe;
        content = new LinearLayout(activity);
        content.setOrientation(LinearLayout.VERTICAL);
        int inset = Math.round(20 * activity.getResources().getDisplayMetrics().density);
        content.setPadding(inset, 0, inset, 0);
        ScrollView scroll = new ScrollView(activity);
        scroll.addView(content);
        dialog = new AlertDialog.Builder(activity).setTitle(initial ? "キーアサインアシスト" : "キーアサイン")
                .setView(scroll).setNegativeButton(initial ? "スキップして続ける" : "閉じる", null).create();
        dialog.setOnDismissListener(ignored -> {
            if (picker != null) picker.dismiss();
            closed.run();
        });
        render();
    }

    void show() { dialog.show(); }

    void dismiss() { dialog.dismiss(); }

    void update(int[] evidence) {
        result = evidence;
        observing = false;
        render();
    }

    private void render() {
        content.removeAllViews();
        CheckBox joystick = new CheckBox(activity);
        joystick.setText("ジョイスティックを使う");
        joystick.setChecked(profile.joystick);
        joystick.setOnClickListener(ignored -> {
            profile.joystick = joystick.isChecked();
            changed.run();
            render();
        });
        content.addView(joystick);
        addButton("十字キーの割り当て　→　" + profile.dpadMode.label, this::chooseDpadMode);
        if (!profile.joystick && profile.dpadMode.isPreset()) {
            addText("左スティックには個別で設定した方向キーを使います。");
        }
        if (profile.joystick) {
            CheckBox swap = new CheckBox(activity);
            swap.setText("ジョイスティックのA/Bを入れ替える");
            swap.setChecked(profile.swapJoystickButtons);
            swap.setOnCheckedChangeListener((view, checked) -> {
                profile.swapJoystickButtons = checked;
                changed.run();
            });
            content.addView(swap);
        }
        addButton(observing ? "キーアサインアシストをやり直す" : "キーアサインアシストを実行", observe);
        if (observing) addText("観測中です。画面を閉じてプレイを続けてください。");
        if (result != null) {
            Set<Integer> keys = suggestedKeys();
            if ((result[0] & 4) != 0) addText("ジョイスティック操作に対応しています。");
            else if ((result[0] & 2) != 0) addText("ジョイスティックの読み出しを検出しました。操作に使えるかは場面によります。");
            if (!keys.isEmpty()) {
                addText("検出したキーを選び、割り当てるパッド操作を指定してください。");
                addButton("検出したキーから割り当てる（" + keys.size() + "件）", () -> chooseKey(keys, this::chooseButton));
            } else if ((result[0] & 9) != 0 && (result[0] & 4) == 0) {
                addText("キーボード入力を検出しました。テキスト入力の可能性があります。この場面では決まった操作キーを特定できませんでした。");
            } else if ((result[0] & 6) == 0) {
                addText("この場面では操作を特定できませんでした。プレイを進めてから再実行できます。");
            }
        }
        for (int button : PadProfile.BUTTONS.keySet()) {
            int assignedKey = PadProfile.directionKey(button) != 0 ? profile.dpadKey(button) : profile.key(button);
            String assignment = profile.usesJoystick(button) ? "ジョイスティック" : PadProfile.KEYS.get(assignedKey);
            Button row = addButton(buttonLabel(button) + "　→　" + assignment,
                    () -> chooseKey(PadProfile.KEYS.keySet(), key -> assign(button, key)));
            row.setEnabled(profile.canAssign(button));
        }
    }

    private void chooseDpadMode() {
        PadProfile.DpadMode[] modes = PadProfile.DpadMode.values();
        String[] labels = new String[modes.length];
        for (int i = 0; i < modes.length; i++) labels[i] = modes[i].label;
        picker = new AlertDialog.Builder(activity).setTitle("十字キーの割り当て")
                .setSingleChoiceItems(labels, profile.dpadMode.ordinal(), (choice, index) -> {
                    choice.dismiss();
                    profile.dpadMode = modes[index];
                    changed.run();
                    render();
                }).setNegativeButton("戻る", null).create();
        picker.show();
    }

    private String buttonLabel(int button) {
        String label = PadProfile.BUTTONS.get(button);
        if (profile.dpadMode.isPreset() || (profile.joystick && !profile.dpadUsesJoystick())) {
            return label.replace("・左スティック", "");
        }
        return label;
    }

    private Set<Integer> suggestedKeys() {
        Set<Integer> keys = new LinkedHashSet<>();
        for (int i = 2; i < result.length; i++) {
            int code = result[i];
            if (PadProfile.KEYS.containsKey(code)) keys.add(code);
            // The E6h character byte alone cannot distinguish these physical keys.
            if (code >= '0' && code <= '9') keys.add(PadProfile.KEYPAD + code);
            if (code >= 0x71 && code <= 0x7a) keys.add(PadProfile.FUNCTION + code - 0x70);
        }
        for (int i = 0; i < GAME_KEYS.length; i++) {
            if ((result[1] & (1 << i)) != 0) keys.add(GAME_KEYS[i]);
        }
        return keys;
    }

    private void chooseKey(Set<Integer> keys, IntConsumer selected) {
        List<Integer> codes = new ArrayList<>(keys);
        if (keys.size() == PadProfile.KEYS.size()) {
            picker = SearchPicker.create(activity, "X1のキーを選ぶ", codes, PadProfile.KEYS::get, selected::accept);
            picker.show();
            return;
        }
        String[] labels = new String[codes.size()];
        for (int i = 0; i < labels.length; i++) labels[i] = PadProfile.KEYS.get(codes.get(i));
        picker = new AlertDialog.Builder(activity).setTitle("X1のキーを選ぶ")
                .setItems(labels, (ignored, index) -> selected.accept(codes.get(index)))
                .setNegativeButton("戻る", null).create();
        picker.show();
    }

    private void chooseButton(int key) {
        List<Integer> buttons = new ArrayList<>(PadProfile.BUTTONS.keySet());
        buttons.removeIf(button -> !profile.canAssign(button));
        AlertDialog capture = new AlertDialog(activity) {
            private int pressed;
            private boolean centered = true;

            @Override public boolean dispatchKeyEvent(KeyEvent event) {
                int code = event.getKeyCode();
                if (!Gamepad.isPad(event) || !buttons.contains(code)) return super.dispatchKeyEvent(event);
                if (event.getAction() == KeyEvent.ACTION_DOWN) pressed = code;
                if (event.getAction() == KeyEvent.ACTION_UP && pressed == code) finish(code);
                return true;
            }

            @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
                if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return super.dispatchGenericMotionEvent(event);
                int code = Gamepad.captureDirection(event, !profile.joystick);
                if (code == 0) centered = true;
                else if (centered && buttons.contains(code)) finish(code);
                return true;
            }

            private void finish(int code) {
                dismiss();
                assign(code, key);
            }
        };
        capture.setTitle(PadProfile.KEYS.get(key) + " を割り当てるパッド操作");
        ListView choices = new ListView(activity);
        List<String> labels = new ArrayList<>();
        for (int button : buttons) labels.add(buttonLabel(button));
        choices.setAdapter(new ArrayAdapter<>(activity, android.R.layout.simple_list_item_1, labels));
        choices.setOnItemClickListener((parent, view, index, id) -> {
            capture.dismiss();
            assign(buttons.get(index), key);
        });
        capture.setView(choices);
        capture.setButton(AlertDialog.BUTTON_NEGATIVE, "戻る", (ignored, which) -> {});
        picker = capture;
        capture.show();
    }

    private void assign(int button, int key) {
        profile.assign(button, key);
        changed.run();
        render();
    }

    private Button addButton(String label, Runnable action) {
        Button button = new Button(activity);
        button.setAllCaps(false);
        button.setText(label);
        button.setOnClickListener(ignored -> action.run());
        content.addView(button);
        return button;
    }

    private void addText(String label) {
        TextView text = new TextView(activity);
        text.setText(label);
        content.addView(text);
    }
}
