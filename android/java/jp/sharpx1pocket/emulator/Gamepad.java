package jp.sharpx1pocket.emulator;

import android.util.SparseArray;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

import java.util.LinkedHashMap;

final class Gamepad {
    // These bits are the X1 joystick lines used by Psg::setJoystick.
    private static final int UP = 1, DOWN = 2, LEFT = 4, RIGHT = 8;
    // Match the Windows controls: Xevious uses trigger 2 for Zapper and trigger 1 for Blaster.
    private static final int ZAPPER = 64, BLASTER = 32;
    private static final int DIRECTIONS = UP | DOWN | LEFT | RIGHT;
    private static final int[] DIRECTION_KEYS = {KeyEvent.KEYCODE_DPAD_UP, KeyEvent.KEYCODE_DPAD_DOWN,
            KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.KEYCODE_DPAD_RIGHT};
    private final SparseArray<State> devices = new SparseArray<>();
    private final LinkedHashMap<Long, Key> heldKeys = new LinkedHashMap<>();
    private final Emulation emulation;
    private final boolean turboKeys;
    private final PadProfile profile;

    private static final class State {
        int keys, hat, stick;
    }

    private static final class Key {
        final int code, gameBit;

        Key(int code, int gameBit) {
            this.code = code;
            this.gameBit = gameBit;
        }
    }

    Gamepad(Emulation emulation, boolean turboKeys, PadProfile profile) {
        this.emulation = emulation;
        this.turboKeys = turboKeys;
        this.profile = profile;
    }

    boolean key(KeyEvent event) {
        boolean down = event.getAction() == KeyEvent.ACTION_DOWN;
        if (!down && event.getAction() != KeyEvent.ACTION_UP) return false;
        int code = event.getKeyCode();
        int deviceId = event.getDeviceId();
        if (!PadProfile.BUTTONS.containsKey(code) || !isPad(event)) return keyboard(event, down);
        int bit = joystickBit(code);
        if (PadProfile.directionKey(code) != 0 || (profile.joystick && bit != 0)) {
            State state = state(deviceId);
            if (down) state.keys |= bit;
            else state.keys &= ~bit;
            updateDirections(deviceId, state);
        } else {
            setHeld(padKeyId(deviceId, code), down, profile.key(code));
        }
        update();
        return true;
    }

    static boolean isPad(KeyEvent event) {
        return KeyEvent.isGamepadButton(event.getKeyCode()) || event.isFromSource(InputDevice.SOURCE_DPAD)
                || event.isFromSource(InputDevice.SOURCE_GAMEPAD) || event.isFromSource(InputDevice.SOURCE_JOYSTICK);
    }

    private int joystickBit(int code) {
        switch (code) {
            case KeyEvent.KEYCODE_DPAD_UP: return UP;
            case KeyEvent.KEYCODE_DPAD_DOWN: return DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT: return LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return RIGHT;
            case KeyEvent.KEYCODE_BUTTON_A: return profile.swapJoystickButtons ? BLASTER : ZAPPER;
            case KeyEvent.KEYCODE_BUTTON_B: return profile.swapJoystickButtons ? ZAPPER : BLASTER;
            default: return 0;
        }
    }

    private static long padKeyId(int deviceId, int code) { return ((long) deviceId << 32) | 0x10000 | code; }

    private void setHeld(long id, boolean down, int code) {
        if (!down || code == 0) {
            heldKeys.remove(id);
            return;
        }
        Key previous = heldKeys.get(id);
        if (previous != null && previous.code == code) return;
        heldKeys.remove(id);
        heldKeys.put(id, new Key(code, turboKeys ? mappedGameKey(code) : 0));
    }

    void quickKey(int code, boolean down) {
        // Touch keys can be held at the same time as a physical keyboard or pad button.
        setHeld(Long.MIN_VALUE | code, down, code);
        update();
    }

    private void updateDirections(int deviceId, State state) {
        int dpad = profile.dpadUsesJoystick() ? 0 : dpadDirections(state);
        int directions = !profile.joystick && dpad == 0 ? state.stick : dpad;
        for (int code : DIRECTION_KEYS) {
            int key = dpad != 0 ? profile.dpadKey(code) : profile.key(code);
            setHeld(padKeyId(deviceId, code), (directions & joystickBit(code)) != 0, key);
        }
    }

    private static int dpadDirections(State state) {
        return (state.keys & DIRECTIONS) | state.hat;
    }

    private boolean keyboard(KeyEvent event, boolean down) {
        int code = event.getKeyCode();
        long keyId = ((long) event.getDeviceId() << 32) | code;
        if (down && heldKeys.containsKey(keyId)) return true;
        // Modifiers may change while a key is held. Release by physical key, not character.
        if (!down && heldKeys.remove(keyId) != null) {
            update();
            return true;
        }
        int key;
        switch (code) {
            case KeyEvent.KEYCODE_SPACE: key = ' '; break;
            case KeyEvent.KEYCODE_ENTER:
            case KeyEvent.KEYCODE_NUMPAD_ENTER: key = '\r'; break;
            case KeyEvent.KEYCODE_DEL: key = '\b'; break;
            case KeyEvent.KEYCODE_TAB: key = '\t'; break;
            case KeyEvent.KEYCODE_ESCAPE: key = 27; break;
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_DPAD_DOWN:
            case KeyEvent.KEYCODE_DPAD_LEFT:
            case KeyEvent.KEYCODE_DPAD_RIGHT: key = PadProfile.directionKey(code); break;
            default:
                if (code >= KeyEvent.KEYCODE_F1 && code <= KeyEvent.KEYCODE_F10) {
                    key = PadProfile.FUNCTION + code - KeyEvent.KEYCODE_F1 + 1;
                } else if (code >= KeyEvent.KEYCODE_NUMPAD_0 && code <= KeyEvent.KEYCODE_NUMPAD_9) {
                    // Use the physical keypad key even when Android's Num Lock is off.
                    key = PadProfile.KEYPAD + '0' + code - KeyEvent.KEYCODE_NUMPAD_0;
                } else {
                    key = event.getUnicodeChar();
                    if (key < 32 || key > 126) key = 0;
                }
                break;
        }
        int gameBit = turboKeys ? gameKeyBit(code) : 0;
        if (key == 0 && gameBit == 0) return false;
        if (down && event.getRepeatCount() == 0) {
            heldKeys.put(keyId, new Key(key, gameBit));
            update();
        }
        return true;
    }

    private static int mappedGameKey(int code) {
        if (code >= PadProfile.KEYPAD + '0' && code <= PadProfile.KEYPAD + '9') {
            return gameKeyBit(KeyEvent.KEYCODE_NUMPAD_0 + code - PadProfile.KEYPAD - '0');
        }
        int letter = Character.toUpperCase(code);
        if (letter >= 'A' && letter <= 'Z') return gameKeyBit(KeyEvent.KEYCODE_A + letter - 'A');
        switch (code) {
            case PadProfile.KEYPAD + '/': return gameKeyBit(KeyEvent.KEYCODE_NUMPAD_DIVIDE);
            case PadProfile.KEYPAD + '-': return gameKeyBit(KeyEvent.KEYCODE_NUMPAD_SUBTRACT);
            case PadProfile.KEYPAD + '+': return gameKeyBit(KeyEvent.KEYCODE_NUMPAD_ADD);
            case PadProfile.KEYPAD + '*': return gameKeyBit(KeyEvent.KEYCODE_NUMPAD_MULTIPLY);
            case ' ': return gameKeyBit(KeyEvent.KEYCODE_SPACE);
            case '\r': return gameKeyBit(KeyEvent.KEYCODE_ENTER);
            case '\t': return gameKeyBit(KeyEvent.KEYCODE_TAB);
            case 27: return gameKeyBit(KeyEvent.KEYCODE_ESCAPE);
            default: return 0;
        }
    }

    private static int gameKeyBit(int code) {
        // Match x1::GameKey. The first E3h reply byte occupies the low eight bits.
        switch (code) {
            case KeyEvent.KEYCODE_Q: return 1 << 7;
            case KeyEvent.KEYCODE_W: return 1 << 6;
            case KeyEvent.KEYCODE_E: return 1 << 5;
            case KeyEvent.KEYCODE_A: return 1 << 4;
            case KeyEvent.KEYCODE_D: return 1 << 3;
            case KeyEvent.KEYCODE_Z: return 1 << 2;
            case KeyEvent.KEYCODE_X: return 1 << 1;
            case KeyEvent.KEYCODE_C: return 1;
            case KeyEvent.KEYCODE_NUMPAD_7: return 1 << 15;
            case KeyEvent.KEYCODE_NUMPAD_4: return 1 << 14;
            case KeyEvent.KEYCODE_NUMPAD_1: return 1 << 13;
            case KeyEvent.KEYCODE_NUMPAD_8: return 1 << 12;
            case KeyEvent.KEYCODE_NUMPAD_2: return 1 << 11;
            case KeyEvent.KEYCODE_NUMPAD_9: return 1 << 10;
            case KeyEvent.KEYCODE_NUMPAD_6: return 1 << 9;
            case KeyEvent.KEYCODE_NUMPAD_3: return 1 << 8;
            case KeyEvent.KEYCODE_ESCAPE: return 1 << 23;
            case KeyEvent.KEYCODE_NUMPAD_DIVIDE: return 1 << 22;
            case KeyEvent.KEYCODE_NUMPAD_SUBTRACT: return 1 << 21;
            case KeyEvent.KEYCODE_NUMPAD_ADD: return 1 << 20;
            case KeyEvent.KEYCODE_NUMPAD_MULTIPLY: return 1 << 19;
            case KeyEvent.KEYCODE_TAB: return 1 << 18;
            case KeyEvent.KEYCODE_BUTTON_START:
            case KeyEvent.KEYCODE_SPACE: return 1 << 17;
            case KeyEvent.KEYCODE_NUMPAD_ENTER:
            case KeyEvent.KEYCODE_ENTER: return 1 << 16;
            default: return 0;
        }
    }

    boolean motion(MotionEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK) || event.getActionMasked() != MotionEvent.ACTION_MOVE) {
            return false;
        }
        int deviceId = event.getDeviceId();
        State state = state(deviceId);
        state.hat = direction(axis(event, MotionEvent.AXIS_HAT_X, 0.5f), axis(event, MotionEvent.AXIS_HAT_Y, 0.5f));
        state.stick = direction(axis(event, MotionEvent.AXIS_X, 0.3f), axis(event, MotionEvent.AXIS_Y, 0.3f));
        updateDirections(deviceId, state);
        update();
        return true;
    }

    void remove(int id) {
        devices.remove(id);
        heldKeys.keySet().removeIf(key -> (int) (key >> 32) == id);
        update();
    }

    void clear() {
        devices.clear();
        heldKeys.clear();
        emulation.clearInput();
    }

    private State state(int id) {
        State existing = devices.get(id);
        if (existing != null) return existing;
        State created = new State();
        devices.put(id, created);
        return created;
    }

    private void update() {
        int bits = 0;
        if (profile.joystick) {
            for (int i = 0; i < devices.size(); i++) {
                State device = devices.valueAt(i);
                int dpad = profile.dpadUsesJoystick() ? dpadDirections(device) : 0;
                bits |= (device.keys & (ZAPPER | BLASTER)) | (dpad != 0 ? dpad : device.stick);
            }
        }
        // Ordinary key input reports the last held key. E3h reports all held game keys.
        int heldKey = 0, gameKeys = 0;
        for (Key key : heldKeys.values()) {
            if (key.code != 0) heldKey = key.code;
            gameKeys |= key.gameBit;
        }
        emulation.setControls(bits, heldKey, gameKeys);
    }

    private static int direction(float x, float y) {
        int horizontal = x < 0 ? LEFT : x > 0 ? RIGHT : 0;
        int vertical = y < 0 ? UP : y > 0 ? DOWN : 0;
        return horizontal | vertical;
    }

    static int captureDirection(MotionEvent event, boolean includeStick) {
        float x = axis(event, MotionEvent.AXIS_HAT_X, 0.5f);
        float y = axis(event, MotionEvent.AXIS_HAT_Y, 0.5f);
        if (includeStick && x == 0 && y == 0) {
            x = axis(event, MotionEvent.AXIS_X, 0.45f);
            y = axis(event, MotionEvent.AXIS_Y, 0.45f);
        }
        if (Math.abs(x) > Math.abs(y)) return x < 0 ? KeyEvent.KEYCODE_DPAD_LEFT : KeyEvent.KEYCODE_DPAD_RIGHT;
        if (y != 0) return y < 0 ? KeyEvent.KEYCODE_DPAD_UP : KeyEvent.KEYCODE_DPAD_DOWN;
        return 0;
    }

    private static float axis(MotionEvent event, int axis, float threshold) {
        InputDevice device = event.getDevice();
        InputDevice.MotionRange range = device == null ? null : device.getMotionRange(axis, event.getSource());
        float value = event.getAxisValue(axis);
        return Math.abs(value) > Math.max(threshold, range == null ? 0 : range.getFlat()) ? value : 0;
    }
}
