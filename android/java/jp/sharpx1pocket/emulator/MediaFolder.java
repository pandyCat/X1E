package jp.sharpx1pocket.emulator;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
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

    static MediaFolder scan(ContentResolver resolver, Uri tree) throws IOException {
        MediaFolder folder = new MediaFolder();
        ArrayDeque<Directory> pending = new ArrayDeque<>();
        Set<String> visited = new HashSet<>();
        pending.add(new Directory(DocumentsContract.getTreeDocumentId(tree), "", 0));
        while (!pending.isEmpty()) {
            Directory directory = pending.removeFirst();
            if (visited.add(directory.id)) folder.scanDirectory(resolver, tree, directory, pending);
        }
        folder.roms.sort(Comparator.comparing(rom -> rom.name, String.CASE_INSENSITIVE_ORDER));
        folder.disks.sort(Comparator.comparing(disk -> disk.label, String.CASE_INSENSITIVE_ORDER));
        folder.tapes.sort(Comparator.comparing(tape -> tape.label, String.CASE_INSENSITIVE_ORDER));
        return folder;
    }

    private void scanDirectory(ContentResolver resolver, Uri tree, Directory directory,
                               ArrayDeque<Directory> pending) throws IOException {
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, directory.id);
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID,
                DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE,
                DocumentsContract.Document.COLUMN_SIZE};
        Entry ipl = null;
        Entry turboIpl = null;
        Entry font = null;
        Entry font16 = null;
        Entry kanjiLevel2 = null;
        Entry[] kanji = new Entry[KANJI_FILES.size()];
        try (Cursor cursor = resolver.query(children, columns, null, null, null)) {
            if (cursor == null) throw new IOException("フォルダを開けません");
            while (cursor.moveToNext()) {
                String id = cursor.getString(0);
                String file = cursor.getString(1);
                if (id == null || file == null) continue;
                String path = directory.path.isEmpty() ? file : directory.path + "/" + file;
                if (DocumentsContract.Document.MIME_TYPE_DIR.equals(cursor.getString(2))) {
                    pending.addLast(new Directory(id, path, directory.depth + 1));
                    continue;
                }
                String lower = file.toLowerCase(Locale.ROOT);
                int kanjiChip = KANJI_FILES.indexOf(lower);
                boolean mediaFile = directory.depth <= 1
                        && (lower.endsWith(".d88") || lower.endsWith(".2d") || lower.endsWith(".tap"));
                if (kanjiChip < 0 && !lower.equals(KANJI_LEVEL2_FILE)
                        && !lower.equals("iplrom.x1") && !lower.equals("iplrom.x1t") && !lower.equals("fnt0808.x1")
                        && !lower.equals("fnt0816.x1") && !mediaFile) continue;
                Entry entry = new Entry(DocumentsContract.buildDocumentUriUsingTree(tree, id), path);
                long size = cursor.isNull(3) ? -1 : cursor.getLong(3);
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
        }
        String label = directory.path.isEmpty() ? "選択フォルダ直下" : directory.path;
        if (ipl != null && font != null) roms.add(new RomSet(MachineModel.X1CK, ipl, font, null, kanji, null, label));
        if (turboIpl != null && font != null) {
            roms.add(new RomSet(MachineModel.TURBO30, turboIpl, font, font16, kanji, kanjiLevel2, label));
        }
    }
}
