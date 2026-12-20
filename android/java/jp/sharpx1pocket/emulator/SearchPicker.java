package jp.sharpx1pocket.emulator;

import android.app.AlertDialog;
import android.content.Context;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;
import java.util.function.Function;

final class SearchPicker {
    private static final class Choice<T> {
        final T value;
        final String label, searchable;

        Choice(T value, String label) {
            this.value = value;
            this.label = label;
            this.searchable = SearchQuery.normalize(label);
        }

        @Override public String toString() { return label; }
    }

    static <T> AlertDialog create(Context context, String title, List<T> values, Function<T, String> describe,
                                   Consumer<T> selected) {
        List<Choice<T>> all = new ArrayList<>(values.size());
        for (T value : values) all.add(new Choice<>(value, describe.apply(value)));

        float density = context.getResources().getDisplayMetrics().density;
        LinearLayout content = new LinearLayout(context);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(Math.round(16 * density), 0, Math.round(16 * density), 0);
        LinearLayout search = new LinearLayout(context);
        search.setGravity(Gravity.CENTER_VERTICAL);
        content.addView(search, new LinearLayout.LayoutParams(-1, -2));

        EditText query = new EditText(context);
        query.setId(View.generateViewId());
        query.setSingleLine(true);
        query.setHint("名前で絞り込む");
        query.setInputType(InputType.TYPE_CLASS_TEXT);
        query.setImeOptions(EditorInfo.IME_ACTION_SEARCH | EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        search.addView(query, new LinearLayout.LayoutParams(0, -2, 1));
        Button clear = new Button(context);
        clear.setText("クリア");
        clear.setEnabled(false);
        clear.setOnClickListener(view -> {
            query.setText("");
            query.requestFocus();
        });
        search.addView(clear);
        Button back = new Button(context);
        back.setText("戻る");
        search.addView(back);

        FrameLayout results = new FrameLayout(context);
        int listHeight = Math.min(context.getResources().getDisplayMetrics().heightPixels / 2, Math.round(240 * density));
        content.setMinimumHeight(listHeight + Math.round(48 * density));
        content.addView(results, new LinearLayout.LayoutParams(-1, 0, 1));
        ListView list = new ListView(context);
        list.setId(View.generateViewId());
        list.setFocusableInTouchMode(true);
        results.addView(list, new FrameLayout.LayoutParams(-1, -1));
        TextView empty = new TextView(context);
        empty.setText("一致する候補がありません");
        empty.setGravity(Gravity.CENTER);
        results.addView(empty, new FrameLayout.LayoutParams(-1, -1));
        list.setEmptyView(empty);
        list.setNextFocusUpId(query.getId());
        query.setNextFocusDownId(list.getId());
        ArrayAdapter<Choice<T>> adapter = new ArrayAdapter<>(context, android.R.layout.simple_list_item_1, new ArrayList<>(all));
        list.setAdapter(adapter);

        query.addTextChangedListener(new TextWatcher() {
            @Override public void beforeTextChanged(CharSequence text, int start, int count, int after) { }
            @Override public void onTextChanged(CharSequence text, int start, int before, int count) {
                SearchQuery filter = new SearchQuery(text.toString());
                adapter.setNotifyOnChange(false);
                adapter.clear();
                for (Choice<T> choice : all) if (filter.matches(choice.searchable)) adapter.add(choice);
                adapter.notifyDataSetChanged();
                list.setSelection(0);
                clear.setEnabled(text.length() != 0);
            }
            @Override public void afterTextChanged(Editable text) { }
        });
        query.setOnEditorActionListener((view, action, event) -> {
            if (action != EditorInfo.IME_ACTION_SEARCH) return false;
            context.getSystemService(InputMethodManager.class).hideSoftInputFromWindow(query.getWindowToken(), 0);
            if (!adapter.isEmpty()) list.requestFocus();
            return true;
        });

        AlertDialog dialog = new AlertDialog.Builder(context).setTitle(title).setView(content).create();
        back.setOnClickListener(view -> dialog.dismiss());
        dialog.setOnShowListener(event -> {
            dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_ALWAYS_HIDDEN
                    | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
            list.requestFocus();
            list.setSelection(0);
        });
        list.setOnItemClickListener((parent, row, index, id) -> {
            Choice<T> choice = adapter.getItem(index);
            dialog.dismiss();
            selected.accept(choice.value);
        });
        return dialog;
    }
}
