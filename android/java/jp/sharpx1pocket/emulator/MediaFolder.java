package jp.sharpx1pocket.emulator;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.util.AtomicFile;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.io.InputStream;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Locale;
import java.util.Set;

final class MediaFolder {
    private static final int KANJI_CHIP_BYTES = 32 * 1024;
    private static final int KANJI_LEVEL2_BYTES = 306176;
    private static final List<String> KANJI_FILES = Arrays.asList("kanji1.rom", "kanji2.rom", "kanji3.rom", "kanji4.rom");
    private static final String KANJI_LEVEL2_FILE = "kanji-level2.rom";
    private static final int FONT_BYTES = 2048;

    private static final class Directory {
        final String id, path;
        final int depth;

        Directory(String id, String path, int depth) {
            this.id = id;
            this.path = path;
            this.depth = depth;
        }
    }

    static final class Entry {
        final Uri uri;
        final String label;

        Entry(Uri uri, String label) {
            this.uri = uri;
            this.label = label;
        }

        boolean isRaw2D() { return label.toLowerCase(Locale.ROOT).endsWith(".2d"); }
        boolean isTape() { return label.toLowerCase(Locale.ROOT).endsWith(".tap"); }

        byte[] read(ContentResolver resolver, int maximum, boolean exact) throws IOException {
            try (InputStream input = resolver.openInputStream(uri)) {
                if (input == null) throw new IOException(label + " を開けません");
                ByteArrayOutputStream data = new ByteArrayOutputStream();
                byte[] buffer = new byte[8192];
                int count;
                while ((count = input.read(buffer)) != -1) {
                    if (count > maximum - data.size()) throw new IOException(label + " のサイズが上限を超えています");
                    data.write(buffer, 0, count);
                }
                if (data.size() == 0 || (exact && data.size() != maximum)) {
                    throw new IOException(label + " のサイズが正しくありません");
                }
                return data.toByteArray();
            } catch (FileNotFoundException | SecurityException | IllegalArgumentException error) {
                throw new IOException(label + " を開けません。ファイルを確認し、必要ならフォルダを選び直してください。", error);
            }
        }

        @Override public String toString() { return label; }
    }

    static final class RomSet {
        final MachineModel model;
        final Entry ipl;
        final Entry font, font16;
        final String name;
        private final Entry[] kanji;
        private final Entry kanjiLevel2;
        private final int kanjiCount;

        RomSet(MachineModel model, Entry ipl, Entry font, Entry font16, Entry[] kanji, Entry kanjiLevel2, String name) {
            this.model = model;
            this.ipl = ipl;
            this.font = font;
            this.font16 = font16;
            this.kanji = kanji;
            this.kanjiLevel2 = kanjiLevel2;
            this.name = name;
            int count = 0;
            for (Entry chip : kanji) if (chip != null) count++;
            this.kanjiCount = count;
        }

        byte[] readKanji(ContentResolver resolver) throws IOException {
            if (kanjiCount != kanji.length) return null;
            byte[] chips = new byte[kanji.length * KANJI_CHIP_BYTES];
            for (int i = 0; i < kanji.length; i++) {
                byte[] chip = kanji[i].read(resolver, KANJI_CHIP_BYTES, true);
                System.arraycopy(chip, 0, chips, i * KANJI_CHIP_BYTES, KANJI_CHIP_BYTES);
            }
            return chips;
        }

        byte[] readKanjiLevel2(ContentResolver resolver) throws IOException {
            if (kanjiLevel2 == null) return null;
            if (kanjiCount != kanji.length) throw new IOException("第2水準漢字ROMには第1水準のROM 4本が必要です");
            return kanjiLevel2.read(resolver, KANJI_LEVEL2_BYTES, true);
        }

        @Override public String toString() {
            if (kanjiLevel2 != null && kanjiCount == kanji.length) return name + "（漢字ROM 第1・第2水準）";
            if (kanjiCount == 0) return name;
            if (kanjiCount == kanji.length) return name + "（漢字ROM）";
            return name + "（漢字ROM " + kanjiCount + "/" + kanji.length + "本）";
        }
    }

    final List<RomSet> roms = new ArrayList<>();
    final List<Entry> disks = new ArrayList<>();
    private final List<Entry> tapes = new ArrayList<>();

    List<Entry> mediaFor(MediaSlot slot) { return slot == MediaSlot.TAPE ? tapes : disks; }

    List<Entry> bootMediaFor(MachineModel model) {
        if (model != MachineModel.X1CK || tapes.isEmpty()) return disks;
        List<Entry> entries = new ArrayList<>(disks);
        entries.addAll(tapes);
        entries.sort(Comparator.comparing(entry -> entry.label, String.CASE_INSENSITIVE_ORDER));
        return entries;
    }

    List<RomSet> romsFor(MachineModel model) {
        List<RomSet> matches = new ArrayList<>();
        for (RomSet rom : roms) if (rom.model == model) matches.add(rom);
        return matches;
    }

    private static final int INDEX_VERSION = 1;

    static final class Index {
        final Uri tree;
        final MediaFolder folder;

        Index(Uri tree, MediaFolder folder) {
            this.tree = tree;
            this.folder = folder;
        }
    }

    static boolean isAvailable(ContentResolver resolver, Uri tree) {
        try {
            Uri root = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
            String[] columns = {DocumentsContract.Document.COLUMN_MIME_TYPE};
            try (Cursor cursor = resolver.query(root, columns, null, null, null)) {
                return cursor != null && cursor.moveToFirst()
                        && DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(0));
            }
        } catch (RuntimeException unavailable) {
            return false;
        }
    }

    static Index load(AtomicFile file, ContentResolver resolver) throws IOException, JSONException {
        JSONObject index = new JSONObject(new String(file.readFully(), StandardCharsets.UTF_8));
        if (index.getInt("version") != INDEX_VERSION) throw new IOException("Unsupported media index version");
        Uri tree = Uri.parse(index.getString("tree"));
        MediaFolder folder = isAvailable(resolver, tree) ? fromDirectories(tree, index.getJSONArray("directories")) : null;
        return new Index(tree, folder);
    }

    static MediaFolder scan(ContentResolver resolver, Uri tree, AtomicFile file) throws IOException, JSONException {
        JSONArray directories = new JSONArray();
        ArrayDeque<Directory> pending = new ArrayDeque<>();
        Set<String> visited = new HashSet<>();
        pending.add(new Directory(DocumentsContract.getTreeDocumentId(tree), "", 0));
        while (!pending.isEmpty()) {
            Directory directory = pending.removeFirst();
            if (visited.add(directory.id)) {
                directories.put(new JSONObject().put("path", directory.path).put("depth", directory.depth)
                        .put("files", readDirectory(resolver, tree, directory, pending)));
            }
        }
        MediaFolder folder = fromDirectories(tree, directories);
        JSONObject index = new JSONObject().put("version", INDEX_VERSION).put("tree", tree.toString())
                .put("directories", directories);
        FileOutputStream output = file.startWrite();
        try {
            output.write(index.toString().getBytes(StandardCharsets.UTF_8));
            file.finishWrite(output);
        } catch (IOException | RuntimeException error) {
            file.failWrite(output);
            throw error;
        }
        return folder;
    }

    private static MediaFolder fromDirectories(Uri tree, JSONArray directories) throws JSONException {
        MediaFolder folder = new MediaFolder();
        for (int i = 0; i < directories.length(); i++) {
            JSONObject directory = directories.getJSONObject(i);
            folder.addDirectory(tree, directory.getString("path"), directory.getInt("depth"),
                    directory.getJSONArray("files"));
        }
        folder.roms.sort(Comparator.comparing(rom -> rom.name, String.CASE_INSENSITIVE_ORDER));
        folder.disks.sort(Comparator.comparing(disk -> disk.label, String.CASE_INSENSITIVE_ORDER));
        folder.tapes.sort(Comparator.comparing(tape -> tape.label, String.CASE_INSENSITIVE_ORDER));
        return folder;
    }

    private static JSONArray readDirectory(ContentResolver resolver, Uri tree, Directory directory,
                               ArrayDeque<Directory> pending) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, directory.id);
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE};
        JSONArray files = new JSONArray();
        try (Cursor cursor = resolver.query(children, columns, null, null, null)) {
            if (cursor == null) throw new IOException("フォルダを開けません");
            while (cursor.moveToNext()) {
                String id = cursor.getString(0);
                String name = cursor.getString(1);
                if (id == null || name == null) continue;
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(2))) {
                    String path = directory.path.isEmpty() ? name : directory.path + "/" + name;
                    pending.addLast(new Directory(id, path, directory.depth + 1));
                } else {
                    files.put(new JSONArray().put(id).put(name).put(cursor.isNull(3) ? -1 : cursor.getLong(3)));
                }
            }
        }
        return files;
    }

    private void addDirectory(Uri tree, String directory, int depth, JSONArray files) throws JSONException {
        Entry ipl = null;
        Entry turboIpl = null;
        Entry font = null;
        Entry font16 = null;
        Entry kanjiLevel2 = null;
        Entry[] kanji = new Entry[KANJI_FILES.size()];
        for (int i = 0; i < files.length(); i++) {
            JSONArray file = files.getJSONArray(i);
            String id = file.getString(0);
            String name = file.getString(1);
            String path = directory.isEmpty() ? name : directory + "/" + name;
            String lower = name.toLowerCase(Locale.ROOT);
            int kanjiChip = KANJI_FILES.indexOf(lower);
            boolean mediaFile = depth <= 1
                    && (lower.endsWith(".d88") || lower.endsWith(".2d") || lower.endsWith(".tap"));
            if (kanjiChip < 0 && !lower.equals(KANJI_LEVEL2_FILE)
                    && !lower.equals("iplrom.x1") && !lower.equals("iplrom.x1t") && !lower.equals("fnt0808.x1")
                    && !lower.equals("fnt0816.x1") && !mediaFile) continue;
            Entry entry = new Entry(DocumentsContract.buildDocumentUriUsingTree(tree, id), path);
            long size = file.getLong(2);
            if (kanjiChip >= 0) kanji[kanjiChip] = entry;
            else if (lower.equals(KANJI_LEVEL2_FILE)) kanjiLevel2 = entry;
            else if (lower.equals("iplrom.x1")) {
                if (size < 0 || size == MachineModel.X1CK.iplBytes) ipl = entry;
            } else if (lower.equals("iplrom.x1t")) {
                if (size < 0 || size == MachineModel.TURBO30.iplBytes) turboIpl = entry;
            } else if (lower.equals("fnt0808.x1")) {
                if (size < 0 || size == FONT_BYTES) font = entry;
            } else if (lower.equals("fnt0816.x1")) font16 = entry;
            else if (lower.endsWith(".tap")) tapes.add(entry);
            else disks.add(entry);
        }
        String label = directory.isEmpty() ? "選択フォルダ直下" : directory;
        if (ipl != null && font != null) roms.add(new RomSet(MachineModel.X1CK, ipl, font, null, kanji, null, label));
        if (turboIpl != null && font != null) {
            roms.add(new RomSet(MachineModel.TURBO30, turboIpl, font, font16, kanji, kanjiLevel2, label));
        }
    }
}
