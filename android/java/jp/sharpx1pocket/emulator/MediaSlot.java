package jp.sharpx1pocket.emulator;

import android.content.ContentResolver;

import java.io.File;
import java.io.IOException;
import java.security.NoSuchAlgorithmException;

enum MediaSlot {
    DRIVE0(0, "ドライブ0"), DRIVE1(1, "ドライブ1"), TAPE(2, "カセット");

    final int nativeId;
    final String label;

    MediaSlot(int nativeId, String label) {
        this.nativeId = nativeId;
        this.label = label;
    }

    Image read(ContentResolver resolver, File filesDir, MachineModel model, MediaFolder.Entry entry)
            throws IOException, NoSuchAlgorithmException {
        Image image = readOriginal(resolver, entry);
        return this == DRIVE1 && model == MachineModel.X1CK && entry != null ? image.openCopy(filesDir, entry) : image;
    }

    Image readOriginal(ContentResolver resolver, MediaFolder.Entry entry) throws IOException {
        if (entry == null) return new Image(null, false, null, "");
        if ((this == TAPE) != entry.isTape()) throw new IOException("メディアの形式が装着先と一致しません。");
        byte[] original = entry.read(resolver, this == TAPE ? 32 * 1024 * 1024 : 4 * 1024 * 1024, false);
        return new Image(original, entry.isRaw2D(), null, StateStore.fingerprint(original));
    }

    static final class Image {
        final byte[] data;
        final boolean raw2d;
        final DiskWorkingCopy copy;
        final String fingerprint;

        Image(byte[] data, boolean raw2d, DiskWorkingCopy copy, String fingerprint) {
            this.data = data;
            this.raw2d = raw2d;
            this.copy = copy;
            this.fingerprint = fingerprint;
        }

        Image openCopy(File filesDir, MediaFolder.Entry entry) throws IOException, NoSuchAlgorithmException {
            DiskWorkingCopy working = new DiskWorkingCopy(filesDir, entry.uri, data, raw2d);
            return new Image(working.load(data), raw2d, working, fingerprint);
        }
    }
}
