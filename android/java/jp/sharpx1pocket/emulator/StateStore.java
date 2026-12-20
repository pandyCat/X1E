package jp.sharpx1pocket.emulator;

import android.content.ContentResolver;
import android.database.Cursor;
import android.net.Uri;
import android.provider.DocumentsContract;
import android.util.AtomicFile;

import java.io.BufferedInputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;
import java.util.UUID;
import java.util.zip.CRC32;

final class StateStore {
    static final int SLOT_COUNT = 4;
    private static final int MAGIC = 0x58315354; // X1ST
    private static final int VERSION = 1;
    private static final int MAX_PAYLOAD = 6 * 1024 * 1024;
    private static final char[] HEX = "0123456789abcdef".toCharArray();
    private final ContentResolver resolver;
    private final File local;
    private final Uri tree;

    StateStore(ContentResolver resolver, File filesDir, Uri tree) {
        this.resolver = resolver;
        this.local = new File(filesDir, "save-states");
        this.tree = tree;
    }

    static final class Identity {
        final MachineModel model;
        final String title, rom;
        private final String[] media;

        Identity(MachineModel model, String title, String rom, String[] media) {
            this.model = model;
            this.title = title;
            this.rom = rom;
            this.media = media.clone();
        }

        String prefix(int slot) { return "SharpX1-" + model.id + "-" + title + "-" + (slot + 1); }
    }

    static final class Slot {
        final int number;
        private final File file;
        private final Uri document;
        final long savedAt;
        final boolean compatible;

        Slot(int number, File file, Uri document, long savedAt, boolean compatible) {
            this.number = number;
            this.file = file;
            this.document = document;
            this.savedAt = savedAt;
            this.compatible = compatible;
        }

        boolean occupied() { return file != null || document != null; }
    }

    private static final class Document {
        final String name;
        final Uri uri;

        Document(String name, Uri uri) {
            this.name = name;
            this.uri = uri;
        }
    }

    private static final class Header {
        final long savedAt;
        final boolean compatible;

        Header(long savedAt, boolean compatible) {
            this.savedAt = savedAt;
            this.compatible = compatible;
        }
    }

    Slot[] list(Identity identity) throws IOException {
        Slot[] slots = new Slot[SLOT_COUNT];
        List<Document> documents = tree == null ? null : documents();
        for (int i = 0; i < slots.length; i++) {
            if (documents == null) {
                File file = new File(local, identity.prefix(i) + ".x1state");
                AtomicFile atomic = new AtomicFile(file);
                try (DataInputStream input = new DataInputStream(atomic.openRead())) {
                    Header header = readHeader(input, identity);
                    slots[i] = new Slot(i, file, null, header.savedAt, header.compatible);
                } catch (IOException error) {
                    boolean exists = file.exists() || new File(file.getPath() + ".bak").exists();
                    slots[i] = new Slot(i, exists ? file : null, null, 0, false);
                }
            } else {
                Document latest = null;
                for (Document candidate : documents) {
                    if (belongsTo(candidate, identity, i) && (latest == null || candidate.name.compareTo(latest.name) > 0)) {
                        latest = candidate;
                    }
                }
                if (latest == null) {
                    slots[i] = new Slot(i, null, null, 0, false);
                } else {
                    try (DataInputStream input = open(latest.uri)) {
                        Header header = readHeader(input, identity);
                        slots[i] = new Slot(i, null, latest.uri, header.savedAt, header.compatible);
                    } catch (IOException error) {
                        slots[i] = new Slot(i, null, latest.uri, 0, false);
                    }
                }
            }
        }
        return slots;
    }

    byte[] load(Identity identity, Slot slot) throws IOException {
        if (!slot.occupied()) throw new IOException("このスロットは空です。");
        try (DataInputStream input = slot.document == null
                ? new DataInputStream(new BufferedInputStream(new AtomicFile(slot.file).openRead())) : open(slot.document)) {
            return read(input, identity);
        }
    }

    void save(Identity identity, Slot slot, byte[] payload) throws IOException {
        if (payload.length == 0 || payload.length > MAX_PAYLOAD) throw new IOException("ステートのサイズが正しくありません。");
        long time = System.currentTimeMillis();
        if (tree == null) {
            if (!local.isDirectory() && !local.mkdirs()) throw new IOException("ステート保存先を作成できません。");
            AtomicFile file = new AtomicFile(new File(local, identity.prefix(slot.number) + ".x1state"));
            FileOutputStream stream = file.startWrite();
            try {
                write(stream, identity, time, payload);
                stream.getFD().sync();
                file.finishWrite(stream);
            } catch (IOException | RuntimeException error) {
                file.failWrite(stream);
                throw error;
            }
            return;
        }

        List<Document> previous = documents();
        // Publish a verified new document before removing the old one. Pending documents are invisible to readers.
        for (Document document : previous) {
            if (!belongsTo(document, identity, slot.number)) continue;
            String ordinal = document.name.substring(identity.prefix(slot.number).length() + 1,
                    identity.prefix(slot.number).length() + 20);
            long oldTime = Long.parseLong(ordinal);
            if (oldTime < Long.MAX_VALUE) time = Math.max(time, oldTime + 1);
        }
        String unique = UUID.randomUUID().toString();
        String name = identity.prefix(slot.number) + String.format(Locale.ROOT, "-%019d-", time) + unique + ".x1state";
        Uri pending = DocumentsContract.createDocument(resolver, root(), "application/octet-stream", "SharpX1-pending-" + unique);
        if (pending == null) throw new IOException("保存先にファイルを作成できません。");
        Uri published = null;
        boolean committed = false;
        try {
            try (OutputStream output = resolver.openOutputStream(pending, "wt")) {
                if (output == null) throw new IOException("保存先に書き込めません。");
                write(output, identity, time, payload);
            }
            try (DataInputStream input = open(pending)) {
                if (!Arrays.equals(payload, read(input, identity))) throw new IOException("保存したステートを照合できません。");
            }
            published = DocumentsContract.renameDocument(resolver, pending, name);
            if (published == null) throw new IOException("保存先でステートを確定できません。");
            String[] columns = {DocumentsContract.Document.COLUMN_DISPLAY_NAME};
            try (Cursor cursor = resolver.query(published, columns, null, null, null)) {
                if (cursor == null || !cursor.moveToFirst() || !name.equals(cursor.getString(0))) {
                    throw new IOException("保存先でステートの名前を確定できません。");
                }
            }
            committed = true;
        } finally {
            if (!committed) delete(published == null ? pending : published);
        }
        for (Document document : previous) if (belongsTo(document, identity, slot.number)) delete(document.uri);
    }

    private boolean belongsTo(Document document, Identity identity, int slot) {
        String prefix = identity.prefix(slot) + "-";
        if (!document.name.startsWith(prefix)) return false;
        String suffix = document.name.substring(prefix.length());
        if (!suffix.matches("[0-9]{19}-[a-f0-9-]{36}\\.x1state")) return false;
        try {
            return Long.parseLong(suffix.substring(0, 19)) < Long.MAX_VALUE;
        } catch (NumberFormatException error) {
            return false;
        }
    }

    private Uri root() { return DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree)); }

    private List<Document> documents() throws IOException {
        List<Document> docs = new ArrayList<>();
        Uri children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
        String[] columns = {DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME};
        try (Cursor cursor = resolver.query(children, columns, null, null, null)) {
            if (cursor == null) throw new IOException("ステート保存先を開けません。");
            while (cursor.moveToNext()) {
                String name = cursor.getString(1);
                if (name != null) docs.add(new Document(name, DocumentsContract.buildDocumentUriUsingTree(tree, cursor.getString(0))));
            }
        }
        return docs;
    }

    private DataInputStream open(Uri uri) throws IOException {
        InputStream input = resolver.openInputStream(uri);
        if (input == null) throw new IOException("ステートを読み込めません。");
        return new DataInputStream(new BufferedInputStream(input));
    }

    private void delete(Uri uri) {
        try {
            DocumentsContract.deleteDocument(resolver, uri);
        } catch (IOException | RuntimeException error) {
            // A provider can leave an older version. The newest committed document still wins.
        }
    }

    private static void write(OutputStream stream, Identity identity, long time, byte[] payload) throws IOException {
        DataOutputStream output = new DataOutputStream(stream);
        output.writeInt(MAGIC);
        output.writeInt(VERSION);
        output.writeLong(time);
        output.writeUTF(identity.model.id);
        output.writeUTF(identity.title);
        output.writeUTF(identity.rom);
        for (String digest : identity.media) output.writeUTF(digest);
        output.writeInt(payload.length);
        output.writeInt(checksum(payload));
        output.write(payload);
        output.flush();
    }

    private static Header readHeader(DataInputStream input, Identity identity) throws IOException {
        if (input.readInt() != MAGIC || input.readInt() != VERSION) throw new IOException("ステートの形式が一致しません。");
        long savedAt = input.readLong();
        boolean compatible = identity.model.id.equals(input.readUTF());
        compatible &= identity.title.equals(input.readUTF());
        compatible &= identity.rom.equals(input.readUTF());
        for (String digest : identity.media) compatible &= digest.equals(input.readUTF());
        return new Header(savedAt, compatible);
    }

    private static byte[] read(DataInputStream input, Identity identity) throws IOException {
        if (!readHeader(input, identity).compatible) throw new IOException("機種・ROM・装着メディアが一致しません。");
        int length = input.readInt();
        int expected = input.readInt();
        if (length <= 0 || length > MAX_PAYLOAD) throw new IOException("ステートのサイズが正しくありません。");
        byte[] payload = new byte[length];
        input.readFully(payload);
        if (input.read() != -1 || checksum(payload) != expected) throw new IOException("ステートが壊れています。");
        return payload;
    }

    private static int checksum(byte[] bytes) {
        CRC32 crc = new CRC32();
        crc.update(bytes);
        return (int) crc.getValue();
    }

    static String fingerprint(byte[]... parts) {
        final MessageDigest digest;
        try {
            digest = MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException error) {
            throw new IllegalStateException(error);
        }
        for (byte[] part : parts) {
            int length = part == null ? -1 : part.length;
            for (int shift = 24; shift >= 0; shift -= 8) digest.update((byte) (length >>> shift));
            if (part != null) digest.update(part);
        }
        byte[] bytes = digest.digest();
        char[] hex = new char[bytes.length * 2];
        for (int i = 0; i < bytes.length; i++) {
            hex[i * 2] = HEX[(bytes[i] & 0xff) >> 4];
            hex[i * 2 + 1] = HEX[bytes[i] & 15];
        }
        return new String(hex);
    }
}
