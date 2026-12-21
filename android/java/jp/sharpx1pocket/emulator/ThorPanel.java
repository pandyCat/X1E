package jp.sharpx1pocket.emulator;

import android.app.Presentation;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.graphics.drawable.RippleDrawable;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Bundle;
import android.text.TextUtils;
import android.view.Display;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.EnumMap;
import java.util.List;

final class ThorPanel extends Presentation {
    private static final int BACKGROUND = Color.rgb(19, 23, 29);
    private static final int SURFACE = Color.rgb(35, 41, 49);
    private static final int TEXT = Color.rgb(228, 233, 239);
    private static final int MUTED = Color.rgb(166, 180, 195);
    private static final int CREAM = Color.rgb(255, 228, 180);
    private static final int RED = Color.rgb(227, 81, 52);
    private static final int COMPACT_KEY_HEIGHT = 38;
    private static final int KEY_SPACING = 3;
    private static final int QWERTY_KEY_SPACING = 0;

    interface KeyInput { void send(int code, boolean down); }

    private final KeyInput input;
    private final List<QuickKey> keys = new ArrayList<>();
    private final EnumMap<MediaSlot, TextView> mediaNames = new EnumMap<>(MediaSlot.class);
    private SwipeArea keyboard;
    private LinearLayout quickPage, letterPage;
    private Button quickTab, letterTab;
    private boolean letterPageSelected;
    private LinearLayout startupGuide;
    private TextView mediaHeading;

    static boolean supported() {
        return "AYN".equalsIgnoreCase(Build.MANUFACTURER) && "AYN Thor".equalsIgnoreCase(Build.MODEL);
    }

    static Display lowerDisplay(DisplayManager manager) {
        for (Display display : manager.getDisplays(DisplayManager.DISPLAY_CATEGORY_PRESENTATION)) {
            // Thor firmware exposes the built-in lower panel as Screen-2. Its logical ID can change.
            if ("Screen-2".equals(display.getName()) && display.getState() == Display.STATE_ON) return display;
        }
        return null;
    }

    ThorPanel(Context context, Display display, KeyInput input) {
        super(context, display, android.R.style.Theme_Material_NoActionBar);
        this.input = input;
    }

    @Override protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE
                | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN
                | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);

        LinearLayout content = column();
        content.setBackgroundColor(BACKGROUND);
        content.setPadding(dp(16), dp(16), dp(16), dp(16));

        FrameLayout inputArea = new FrameLayout(getContext());
        content.addView(inputArea, new LinearLayout.LayoutParams(-1, -2));
        keyboard = new SwipeArea(getContext());
        inputArea.addView(keyboard, new FrameLayout.LayoutParams(-1, -2));
        LinearLayout tabs = addKeyRow(keyboard);
        quickTab = addPageTab(tabs, "クイックキー", false);
        letterTab = addPageTab(tabs, "QWERTY", true);

        FrameLayout pages = new FrameLayout(getContext());
        keyboard.addView(pages, new LinearLayout.LayoutParams(-1, -2));
        quickPage = buildQuickPage();
        pages.addView(quickPage, new FrameLayout.LayoutParams(-1, -2));
        letterPage = buildLetterPage();
        pages.addView(letterPage, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER_VERTICAL));
        selectPage(false);

        // An invisible keyboard reserves the same space as the live keys during IPL setup.
        keyboard.setVisibility(View.INVISIBLE);
        startupGuide = column();
        startupGuide.setGravity(Gravity.CENTER_VERTICAL);
        startupGuide.setBackgroundColor(SURFACE);
        startupGuide.setPadding(dp(24), dp(16), dp(24), dp(16));
        startupGuide.addView(heading("クイックキー"));
        TextView help = label("IPL起動後、ここに操作キーが表示されます。", 17, TEXT);
        help.setPadding(0, dp(8), 0, 0);
        startupGuide.addView(help);
        inputArea.addView(startupGuide, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER_VERTICAL));

        mediaHeading = heading("起動時のメディア");
        mediaHeading.setPadding(0, dp(12), 0, dp(3));
        content.addView(mediaHeading);
        addMediaRow(content, MediaSlot.DRIVE0, "FD0");
        addMediaRow(content, MediaSlot.DRIVE1, "FD1");
        addMediaRow(content, MediaSlot.TAPE, "カセット");

        ScrollView scroll = new ScrollView(getContext());
        scroll.setFillViewport(true);
        scroll.addView(content);
        setContentView(scroll);
        getWindow().setLayout(-1, -1);
    }

    private LinearLayout buildQuickPage() {
        LinearLayout page = new LinearLayout(getContext());
        LinearLayout functions = column();
        LinearLayout.LayoutParams functionPosition = new LinearLayout.LayoutParams(0, -2, 5);
        functionPosition.setMarginEnd(dp(12));
        page.addView(functions, functionPosition);
        for (int first = 1; first <= 6; first += 5) {
            LinearLayout row = addKeyRow(functions);
            for (int number = first; number < first + 5; number++) {
                addKey(row, "F" + number, PadProfile.FUNCTION + number, false, 48);
            }
        }
        LinearLayout commands = addKeyRow(functions);
        addKey(commands, "Space", ' ', true, 48);
        addKey(commands, "Return", '\r', true, 48);
        LinearLayout escape = addKeyRow(functions);
        addKey(escape, "Esc", 27, false, 48);
        addSpacer(escape, 1, KEY_SPACING);

        LinearLayout keypad = column();
        page.addView(keypad, new LinearLayout.LayoutParams(0, -2, 3));
        keypad.addView(heading("テンキー"));
        for (int first = 7; first >= 1; first -= 3) {
            LinearLayout row = addKeyRow(keypad);
            for (int number = first; number < first + 3; number++) addKeypadKey(row, number);
        }
        addKeypadKey(addKeyRow(keypad), 0);

        LinearLayout up = addKeyRow(keypad);
        up.setPadding(0, dp(4), 0, 0);
        TextView cursors = label("カーソル", 12, MUTED);
        cursors.setGravity(Gravity.CENTER);
        LinearLayout.LayoutParams cursorLabelPosition = new LinearLayout.LayoutParams(0, dp(COMPACT_KEY_HEIGHT), 1);
        cursorLabelPosition.setMarginEnd(dp(KEY_SPACING));
        up.addView(cursors, cursorLabelPosition);
        addCursorKey(up, "↑", "上", KeyEvent.KEYCODE_DPAD_UP);
        addSpacer(up, 1, KEY_SPACING);
        LinearLayout directions = addKeyRow(keypad);
        addCursorKey(directions, "←", "左", KeyEvent.KEYCODE_DPAD_LEFT);
        addCursorKey(directions, "↓", "下", KeyEvent.KEYCODE_DPAD_DOWN);
        addCursorKey(directions, "→", "右", KeyEvent.KEYCODE_DPAD_RIGHT);
        return page;
    }

    private LinearLayout buildLetterPage() {
        LinearLayout page = column();
        for (String letters : new String[]{"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"}) {
            LinearLayout row = addKeyRow(page);
            float indent = (10 - letters.length()) / 2f;
            if (indent > 0) addSpacer(row, indent, QWERTY_KEY_SPACING);
            for (char letter : letters.toCharArray()) {
                addQwertyKey(row, Character.toString(letter), letter, 70).setTextSize(21);
            }
            if (indent > 0) addSpacer(row, indent, QWERTY_KEY_SPACING);
        }

        LinearLayout commands = addKeyRow(page);
        addSpacer(commands, 0.5f, QWERTY_KEY_SPACING);
        QuickKey space = addQwertyKey(commands, "Space", ' ', 44);
        ((LinearLayout.LayoutParams) space.getLayoutParams()).weight = 2;
        addQwertyKey(commands, "Return", '\r', 44);
        addQwertyKey(commands, "Backspace", '\b', 44);
        addSpacer(commands, 0.5f, QWERTY_KEY_SPACING);
        return page;
    }

    private QuickKey addQwertyKey(LinearLayout row, String label, int code, int height) {
        QuickKey key = addKey(row, label, code, false, height, QWERTY_KEY_SPACING);
        GradientDrawable keyFace = new GradientDrawable();
        keyFace.setColor(SURFACE);
        keyFace.setCornerRadius(dp(4));
        RippleDrawable feedback = new RippleDrawable(ColorStateList.valueOf(0x33ffe4b4), keyFace, null);
        key.setBackgroundTintList(null);
        key.setBackground(new InsetDrawable(feedback, dp(2), dp(3), dp(2), dp(3)));
        return key;
    }

    private Button addPageTab(LinearLayout row, String title, boolean letters) {
        Button tab = new Button(getContext(), null, android.R.attr.borderlessButtonStyle);
        tab.setText(title);
        tab.setAllCaps(false);
        tab.setTextSize(14);
        tab.setPadding(0, 0, 0, 0);
        tab.setTextColor(new ColorStateList(new int[][]{new int[]{android.R.attr.state_selected}, new int[0]},
                new int[]{CREAM, MUTED}));
        tab.setOnClickListener(view -> selectPage(letters));
        row.addView(tab, new LinearLayout.LayoutParams(0, dp(42), 1));
        return tab;
    }

    private void selectPage(boolean letters) {
        if (letterPageSelected != letters) {
            for (QuickKey key : keys) key.release();
        }
        letterPageSelected = letters;
        quickTab.setSelected(!letters);
        letterTab.setSelected(letters);
        quickPage.setVisibility(letters ? View.INVISIBLE : View.VISIBLE);
        letterPage.setVisibility(letters ? View.VISIBLE : View.INVISIBLE);
    }

    void showStartup(MachineModel model, EnumMap<MediaSlot, MediaFolder.Entry> selected) {
        setKeysEnabled(false);
        selectPage(false);
        keyboard.setVisibility(View.INVISIBLE);
        startupGuide.setVisibility(View.VISIBLE);
        mediaHeading.setText("起動時のメディア");
        showMedia(model, selected, selected.containsKey(MediaSlot.TAPE), "未選択");
    }

    void showSession(MachineModel model, EnumMap<MediaSlot, MediaFolder.Entry> mounted, boolean tapeMounted,
                     boolean keysEnabled) {
        keyboard.setVisibility(View.VISIBLE);
        startupGuide.setVisibility(View.GONE);
        mediaHeading.setText("装着中のメディア");
        showMedia(model, mounted, tapeMounted, "未装着");
        setKeysEnabled(keysEnabled);
    }

    private void showMedia(MachineModel model, EnumMap<MediaSlot, MediaFolder.Entry> entries, boolean tapePresent,
                           String emptyLabel) {
        for (MediaSlot slot : MediaSlot.values()) {
            TextView name = mediaNames.get(slot);
            MediaFolder.Entry entry = entries.get(slot);
            if (slot == MediaSlot.TAPE && model != MachineModel.X1CK) name.setText("非対応");
            else if (entry == null || (slot == MediaSlot.TAPE && !tapePresent)) name.setText(emptyLabel);
            else name.setText(entry.label);
        }
    }

    void setKeysEnabled(boolean enabled) {
        for (QuickKey key : keys) {
            if (!enabled) key.release();
            key.setEnabled(enabled);
        }
    }

    @Override protected void onStop() {
        setKeysEnabled(false);
        super.onStop();
    }

    private LinearLayout column() {
        LinearLayout layout = new LinearLayout(getContext());
        layout.setOrientation(LinearLayout.VERTICAL);
        return layout;
    }

    private TextView heading(String title) {
        TextView heading = label(title, 15, CREAM);
        heading.setTypeface(null, Typeface.BOLD);
        return heading;
    }

    private TextView label(String title, int size, int color) {
        TextView label = new TextView(getContext());
        label.setText(title);
        label.setTextSize(size);
        label.setTextColor(color);
        return label;
    }

    private LinearLayout addKeyRow(LinearLayout parent) {
        LinearLayout row = new LinearLayout(getContext());
        parent.addView(row);
        return row;
    }

    private void addKeypadKey(LinearLayout row, int digit) {
        QuickKey key = addKey(row, Integer.toString(digit), PadProfile.KEYPAD + '0' + digit, false, COMPACT_KEY_HEIGHT);
        key.setContentDescription("テンキー " + digit);
    }

    private void addCursorKey(LinearLayout row, String title, String direction, int androidCode) {
        QuickKey key = addKey(row, title, PadProfile.directionKey(androidCode), false, COMPACT_KEY_HEIGHT);
        key.setContentDescription("カーソル " + direction);
    }

    private void addSpacer(LinearLayout row, float weight, int spacing) {
        LinearLayout.LayoutParams spacer = new LinearLayout.LayoutParams(0, 0, weight);
        spacer.setMarginEnd(dp(spacing));
        row.addView(new View(getContext()), spacer);
    }

    private QuickKey addKey(LinearLayout row, String title, int code, boolean accent, int height) {
        return addKey(row, title, code, accent, height, KEY_SPACING);
    }

    private QuickKey addKey(LinearLayout row, String title, int code, boolean accent, int height, int spacing) {
        QuickKey key = new QuickKey(getContext(), code);
        key.setText(title);
        key.setAllCaps(false);
        key.setTextSize(15);
        int[][] states = {new int[]{-android.R.attr.state_enabled}, new int[0]};
        key.setTextColor(new ColorStateList(states, new int[]{0xff78828e, accent ? BACKGROUND : TEXT}));
        key.setBackgroundTintList(new ColorStateList(states, new int[]{SURFACE, accent ? RED : SURFACE}));
        key.setPadding(0, 0, 0, 0);
        key.setMinWidth(0);
        key.setMinimumWidth(0);
        LinearLayout.LayoutParams position = new LinearLayout.LayoutParams(0, dp(height), 1);
        position.setMarginEnd(dp(spacing));
        row.addView(key, position);
        keys.add(key);
        return key;
    }

    private void addMediaRow(LinearLayout parent, MediaSlot slot, String title) {
        LinearLayout row = new LinearLayout(getContext());
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setMinimumHeight(dp(35));
        row.addView(label(title, 14, MUTED), new LinearLayout.LayoutParams(dp(76), -2));
        TextView name = label("未装着", 15, TEXT);
        name.setEllipsize(TextUtils.TruncateAt.END);
        name.setMaxLines(2);
        row.addView(name, new LinearLayout.LayoutParams(0, -2, 1));
        parent.addView(row);
        mediaNames.put(slot, name);
    }

    private int dp(int size) {
        return Math.round(size * getContext().getResources().getDisplayMetrics().density);
    }

    private final class SwipeArea extends LinearLayout {
        private final int touchSlop;
        private float downX, downY;

        SwipeArea(Context context) {
            super(context);
            setOrientation(VERTICAL);
            touchSlop = ViewConfiguration.get(context).getScaledTouchSlop();
        }

        @Override public boolean onInterceptTouchEvent(MotionEvent event) {
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) {
                downX = event.getX();
                downY = event.getY();
            }
            // Intercept before the key sees ACTION_UP, so a swipe cancels the pending tap.
            return event.getActionMasked() == MotionEvent.ACTION_MOVE && isHorizontalSwipe(event, touchSlop);
        }

        @Override public boolean onTouchEvent(MotionEvent event) {
            if (event.getActionMasked() == MotionEvent.ACTION_UP && isHorizontalSwipe(event, dp(40))) {
                selectPage(event.getX() < downX);
            }
            return true;
        }

        private boolean isHorizontalSwipe(MotionEvent event, int distance) {
            float horizontal = Math.abs(event.getX() - downX);
            return horizontal > distance && horizontal > Math.abs(event.getY() - downY);
        }
    }

    private final class QuickKey extends Button {
        private final int code;
        private boolean sentDown;
        private final Runnable press = this::sendDown;

        QuickKey(Context context, int code) {
            super(context);
            this.code = code;
        }

        @Override public boolean onTouchEvent(MotionEvent event) {
            switch (event.getActionMasked()) {
                case MotionEvent.ACTION_DOWN:
                    if (!isEnabled()) return false;
                    setPressed(true);
                    postDelayed(press, ViewConfiguration.getTapTimeout());
                    break;
                case MotionEvent.ACTION_UP:
                    if (isPressed()) {
                        boolean tap = !sentDown;
                        release();
                        if (tap) performClick();
                        else super.performClick();
                    }
                    break;
                case MotionEvent.ACTION_CANCEL:
                    release();
                    break;
                default:
                    break;
            }
            return true;
        }

        @Override public boolean performClick() {
            if (!isEnabled()) return false;
            input.send(code, true);
            input.send(code, false);
            super.performClick();
            return true;
        }

        void release() {
            removeCallbacks(press);
            if (sentDown) {
                sentDown = false;
                input.send(code, false);
            }
            setPressed(false);
        }

        private void sendDown() {
            sentDown = true;
            input.send(code, true);
        }
    }
}
