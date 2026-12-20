package jp.sharpx1pocket.emulator;

import android.net.Uri;
import android.util.AtomicFile;

import java.io.File;
import java.io.FileNotFoundException;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

// The file queue owns the working copies and serializes reads, writes and mount changes.
final class DiskWorkingCopy {
    static final ExecutorService FILES = Executors.newSingleThreadExecutor();
    private static final Map<File, byte[]> unsaved = new HashMap<>();
    private static final Set<File> mounted = new HashSet<>();
    private static final char[] HEX = "0123456789abcdef".toCharArray();
    private final File path;
    private final AtomicFile file;

    DiskWorkingCopy(File filesDir, Uri source, byte[] original, boolean raw2d) throws NoSuchAlgorithmException {
        MessageDigest digest = MessageDigest.getInstance("SHA-256");
        digest.update(source.toString().getBytes(StandardCharsets.UTF_8));
        digest.update((byte) 0);
        byte[] hash = digest.digest(original);
        char[] name = new char[hash.length * 2];
        for (int i = 0; i < hash.length; i++) {
            name[i * 2] = HEX[(hash[i] & 0xff) >> 4];
            name[i * 2 + 1] = HEX[hash[i] & 15];
        }
        path = new File(new File(filesDir, "disk-copies"), new String(name) + (raw2d ? ".2d" : ".d88"));
        file = new AtomicFile(path);
    }

    byte[] load(byte[] original) throws IOException {
        if (mounted.contains(path)) throw new IOException("同じディスクが使用中です。");
        save(null);
        byte[] image;
        try {
            if (path.length() > original.length) throw new IOException("ディスク作業コピーのサイズが異なります。");
            image = file.readFully();
        } catch (FileNotFoundException error) {
            if (path.exists()) throw error;
            image = original;
        }
        if (image.length != original.length) throw new IOException("ディスク作業コピーのサイズが異なります。");
        mounted.add(path);
        return image;
    }

    void save(byte[] image) throws IOException {
        if (image != null) unsaved.put(path, image);
        byte[] latest = unsaved.get(path);
        if (latest == null) return;
        File directory = path.getParentFile();
        if (!directory.isDirectory() && !directory.mkdirs()) throw new IOException("ディスクの保存先を作成できません。");
        FileOutputStream output = file.startWrite();
        try {
            output.write(latest);
            output.getFD().sync();
        } catch (IOException | RuntimeException error) {
            file.failWrite(output);
            throw error;
        }
        file.finishWrite(output);
        if (!Arrays.equals(latest, file.readFully())) throw new IOException("書き込み結果を確認できません。");
        unsaved.remove(path);
    }

    void release() { mounted.remove(path); }
}
