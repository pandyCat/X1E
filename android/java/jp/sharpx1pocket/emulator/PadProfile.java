package jp.sharpx1pocket.emulator;

import android.content.SharedPreferences;
import android.view.KeyEvent;

import java.util.LinkedHashMap;
import java.util.Map;

final class PadProfile {
    enum DpadMode {
        LINKED("ジョイスティック設定に連動"),
        KEYPAD("テンキー 2・4・6・8"),
        CURSOR("カーソルキー"),
        INDIVIDUAL("個別に割り当て");

        final String label;

        DpadMode(String label) { this.label = label; }

        boolean isPreset() { return this == KEYPAD || this == CURSOR; }
    }

    static final int FUNCTION = 0x100, KEYPAD = 0x200;
    static final int RIGHT = 0x1c, LEFT = 0x1d, UP = 0x1e, DOWN = 0x1f;
    static final Map<Integer, String> BUTTONS = buttons();
    static final Map<Integer, String> KEYS = keys();
    private final Map<Integer, Integer> bindings = new LinkedHashMap<>();
    boolean joystick;
    boolean swapJoystickButtons;
    DpadMode dpadMode = DpadMode.LINKED;

    PadProfile(SharedPreferences prefs, String title, boolean defaultSwap) {
        joystick = prefs.getBoolean(title + ".joystick", false);
        swapJoystickButtons = prefs.getBoolean(title + ".swapJoystickButtons", defaultSwap);
        String savedMode = prefs.getString(title + ".dpadMode", "");
        for (DpadMode mode : DpadMode.values()) {
            if (mode.name().equals(savedMode)) dpadMode = mode;
        }
        for (int button : BUTTONS.keySet()) {
            int key = prefs.getInt(title + "." + button, defaultKey(button));
            bindings.put(button, KEYS.containsKey(key) ? key : defaultKey(button));
        }
    }

    static String title(MachineModel model, String media) { return model.id + "." + media; }

    boolean dpadUsesJoystick() { return joystick && dpadMode == DpadMode.LINKED; }

    boolean usesJoystick(int button) {
        if (directionKey(button) != 0) return dpadUsesJoystick();
        return joystick && (button == KeyEvent.KEYCODE_BUTTON_A || button == KeyEvent.KEYCODE_BUTTON_B);
    }

    boolean canAssign(int button) {
        return !usesJoystick(button) && (directionKey(button) == 0 || !dpadMode.isPreset());
    }

    int key(int button) { return bindings.getOrDefault(button, 0); }

    int dpadKey(int button) {
        if (dpadMode == DpadMode.CURSOR) return directionKey(button);
        if (dpadMode != DpadMode.KEYPAD) return key(button);
        switch (button) {
            case KeyEvent.KEYCODE_DPAD_UP: return KEYPAD + '8';
            case KeyEvent.KEYCODE_DPAD_DOWN: return KEYPAD + '2';
            case KeyEvent.KEYCODE_DPAD_LEFT: return KEYPAD + '4';
            case KeyEvent.KEYCODE_DPAD_RIGHT: return KEYPAD + '6';
            default: return 0;
        }
    }

    void assign(int button, int key) { bindings.put(button, key); }

    void save(SharedPreferences prefs, String title) {
        SharedPreferences.Editor edit = prefs.edit().putBoolean(title + ".seen", true)
                .putBoolean(title + ".joystick", joystick)
                .putBoolean(title + ".swapJoystickButtons", swapJoystickButtons)
                .putString(title + ".dpadMode", dpadMode.name());
        for (Map.Entry<Integer, Integer> entry : bindings.entrySet()) {
            edit.putInt(title + "." + entry.getKey(), entry.getValue());
        }
        edit.apply();
    }

    static int directionKey(int button) {
        switch (button) {
            case KeyEvent.KEYCODE_DPAD_UP: return UP;
            case KeyEvent.KEYCODE_DPAD_DOWN: return DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT: return LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return RIGHT;
            default: return 0;
        }
    }

    private static int defaultKey(int button) {
        if (button == KeyEvent.KEYCODE_BUTTON_A) return '\r';
        if (button == KeyEvent.KEYCODE_BUTTON_START) return ' ';
        return directionKey(button);
    }

    private static Map<Integer, String> buttons() {
        Map<Integer, String> labels = new LinkedHashMap<>();
        labels.put(KeyEvent.KEYCODE_DPAD_UP, "十字キー・左スティック 上");
        labels.put(KeyEvent.KEYCODE_DPAD_DOWN, "十字キー・左スティック 下");
        labels.put(KeyEvent.KEYCODE_DPAD_LEFT, "十字キー・左スティック 左");
        labels.put(KeyEvent.KEYCODE_DPAD_RIGHT, "十字キー・左スティック 右");
        int[] codes = {KeyEvent.KEYCODE_BUTTON_A, KeyEvent.KEYCODE_BUTTON_B, KeyEvent.KEYCODE_BUTTON_X,
                KeyEvent.KEYCODE_BUTTON_Y, KeyEvent.KEYCODE_BUTTON_L1, KeyEvent.KEYCODE_BUTTON_R1,
                KeyEvent.KEYCODE_BUTTON_L2, KeyEvent.KEYCODE_BUTTON_R2, KeyEvent.KEYCODE_BUTTON_THUMBL,
                KeyEvent.KEYCODE_BUTTON_THUMBR, KeyEvent.KEYCODE_BUTTON_START};
        String[] names = {"A", "B", "X", "Y", "L1", "R1", "L2", "R2", "L3", "R3", "START"};
        for (int i = 0; i < codes.length; i++) labels.put(codes[i], names[i]);
        return labels;
    }

    private static Map<Integer, String> keys() {
        Map<Integer, String> labels = new LinkedHashMap<>();
        labels.put(0, "未割り当て");
        labels.put(UP, "カーソル ↑");
        labels.put(DOWN, "カーソル ↓");
        labels.put(LEFT, "カーソル ←");
        labels.put(RIGHT, "カーソル →");
        labels.put((int) ' ', "Space");
        labels.put((int) '\r', "Enter");
        labels.put(27, "Esc");
        labels.put((int) '\t', "Tab");
        labels.put((int) '\b', "Backspace");
        for (int n = 1; n <= 10; n++) labels.put(FUNCTION + n, "F" + n);
        for (char key : "0123456789/*-+".toCharArray()) labels.put(KEYPAD + key, "テンキー " + key);
        for (int key = '!'; key <= '~'; key++) labels.put(key, Character.toString((char) key));
        return labels;
    }
}
