package jp.sharpx1pocket.emulator;

import android.content.ContentResolver;
import android.media.AudioAttributes;
import android.media.AudioFormat;
import android.media.AudioManager;
import android.media.AudioTrack;
import android.os.Process;
import android.util.Log;

import java.io.File;
import java.io.IOException;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayDeque;
import java.util.concurrent.CompletableFuture;
import java.util.concurrent.CompletionException;
import java.util.concurrent.locks.LockSupport;
import java.util.function.BiConsumer;
import java.util.function.Consumer;
import java.util.function.LongFunction;

final class Emulation implements Runnable {
    static { System.loadLibrary("x1pocket"); }

    static final AudioAttributes GAME_AUDIO = new AudioAttributes.Builder()
            .setUsage(AudioAttributes.USAGE_GAME).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build();
    private static final int RATE = 48_000;
    private static final long FRAME_NANOS = 1_000_000_000L / 60;
    private static final long DISK_SAVE_NANOS = 1_000_000_000L;
    private static final int KEY_INTERVAL_FRAMES = 8;
    private static final int NO_KEY_CHANGE = -1;
    private final DisplayView view;
    private final MachineModel model;
    private final byte[] ipl, font, font16, kanji, kanjiLevel2;
    private final MediaSlot.Image disk0, disk1, tape;
    private final boolean tapeBoot;
    private final String titleFingerprint, romFingerprint;
    private final String[] mountedFingerprints;
    private byte[] initialState;
    private DiskWorkingCopy diskCopy;
    private final Consumer<String> failure, saveFailure;
    private final CompletableFuture<String> closedAndSaved = new CompletableFuture<>();
    private PausedCommand<?> pendingCommand;
    private final Thread thread = new Thread(this, "Sharp X1 emulation");
    private final Object input = new Object();
    private final ArrayDeque<Integer> keys = new ArrayDeque<>();
    private final ArrayDeque<KeyboardState> keyboardChanges = new ArrayDeque<>();
    private KeyboardState keyboard = new KeyboardState(0, 0);
    private int pad, pressedSinceFrame, keyDelay;
    private volatile boolean playing, soundAllowed, closed, diskSaveFailed;
    private volatile boolean fastDisk, fastTape;
    private volatile int volume;
    private volatile boolean started;
    private volatile int assistFrames;
    private volatile boolean manualAssistRequested;
    private volatile boolean autoAssist;
    private final BiConsumer<Boolean, int[]> assistComplete;
    private final Runnable tapeChanged;
    private volatile boolean tapeMounted;

    private static final class PausedCommand<T> {
        final LongFunction<T> action;
        final CompletableFuture<T> result = new CompletableFuture<>();

        PausedCommand(LongFunction<T> action) { this.action = action; }

        void run(long session) {
            try {
                result.complete(action.apply(session));
            } catch (RuntimeException error) {
                result.completeExceptionally(error);
            }
        }
    }

    private static final class KeyboardState {
        final int heldKey, gameKeys;

        KeyboardState(int heldKey, int gameKeys) {
            this.heldKey = heldKey;
            this.gameKeys = gameKeys;
        }
    }

    Emulation(DisplayView view, MachineModel model, byte[] ipl, byte[] font, byte[] font16, byte[] kanji, byte[] kanjiLevel2,
              MediaSlot.Image disk0, MediaSlot.Image disk1, MediaSlot.Image tape, boolean tapeBoot,
              String romFingerprint, byte[] initialState, Consumer<String> failure, Consumer<String> saveFailure,
              boolean autoAssist, BiConsumer<Boolean, int[]> assistComplete, Runnable tapeChanged) {
        this.view = view;
        this.model = model;
        this.ipl = ipl;
        this.font = font;
        this.font16 = font16;
        this.kanji = kanji;
        this.kanjiLevel2 = kanjiLevel2;
        this.disk0 = disk0;
        this.disk1 = disk1;
        this.tape = tape;
        this.tapeBoot = tapeBoot;
        this.romFingerprint = romFingerprint;
        this.titleFingerprint = tapeBoot ? tape.fingerprint : disk0.fingerprint;
        this.mountedFingerprints = new String[]{disk0.fingerprint, disk1.fingerprint, tape.fingerprint};
        this.initialState = initialState;
        this.diskCopy = disk1.copy;
        this.failure = failure;
        this.saveFailure = saveFailure;
        this.autoAssist = autoAssist;
        this.assistComplete = assistComplete;
        this.tapeChanged = tapeChanged;
        this.tapeMounted = tape.data != null;
    }

    void launch() { thread.start(); }
    void setControls(int bits, int heldKey, int gameKeys) {
        synchronized (input) {
            pressedSinceFrame |= bits & ~pad & 0x60;
            pad = bits;
            if (heldKey != keyboard.heldKey || gameKeys != keyboard.gameKeys) {
                keyboard = new KeyboardState(heldKey, gameKeys);
                keyboardChanges.addLast(keyboard);
            }
        }
    }

    void typeLine(String text) {
        synchronized (input) {
            for (int i = 0; i < text.length(); i++) keys.addLast((int) text.charAt(i));
            keys.addLast((int) '\r');
        }
    }

    void clearInput() {
        synchronized (input) {
            pad = 0;
            pressedSinceFrame = 0;
            keys.clear();
            keyDelay = 0;
            keyboard = new KeyboardState(0, 0);
            keyboardChanges.clear();
            keyboardChanges.addLast(keyboard);
        }
    }

    synchronized void setPlaying(boolean value) {
        playing = value;
        notifyAll();
    }

    void setSoundAllowed(boolean value) { soundAllowed = value; }
    void setVolume(int percent) { volume = percent; }
    void setFastDisk(boolean value) { fastDisk = value; }
    void setFastTape(boolean value) { fastTape = value; }
    boolean isFastDisk() { return fastDisk; }
    boolean isFastTape() { return fastTape; }
    boolean isTapeMounted() { return tapeMounted; }
    boolean canSaveState() { return started && hasStateTitle(); }
    boolean hasStateTitle() { return !titleFingerprint.isEmpty(); }
    boolean observingInput() { return manualAssistRequested || assistFrames != 0 || (autoAssist && started); }
    void observeInput() { manualAssistRequested = true; }

    private void startObservation(long session) {
        beginInputAssist(session);
        assistFrames = 360;
    }

    private synchronized <T> CompletableFuture<T> whilePaused(LongFunction<T> action) {
        PausedCommand<T> command = new PausedCommand<>(action);
        if (closed || playing || pendingCommand != null) {
            command.result.completeExceptionally(new IllegalStateException("エミュレーションを操作できません。"));
            return command.result;
        }
        pendingCommand = command;
        notifyAll();
        return command.result;
    }

    CompletableFuture<String> flushPausedDisk() {
        return whilePaused(session -> queueDiskSave(session, true, false)).thenCompose(result -> result);
    }

    CompletableFuture<Boolean> hasPausedTape() {
        return whilePaused(Emulation::hasTape);
    }

    CompletableFuture<StateStore.Identity> stateIdentity() {
        return whilePaused(session -> {
            String[] media = mountedFingerprints.clone();
            if (!media[2].isEmpty() && !hasTape(session)) media[2] = "";
            return new StateStore.Identity(model, titleFingerprint, romFingerprint, media);
        });
    }

    CompletableFuture<byte[]> captureState() { return whilePaused(Emulation::saveState); }

    CompletableFuture<Void> restoreState(byte[] state) {
        return flushPausedDisk().thenCompose(error -> {
            if (error != null) throw new IllegalStateException(error);
            return whilePaused(session -> {
                applyState(session, state);
                return null;
            });
        });
    }

    private void applyState(long session, byte[] state) {
        int[] frame = new int[DisplayView.WIDTH * model.maxHeight];
        int height = loadState(session, state, frame);
        if (tapeChanged != null) updateTapeMounted(session);
        autoAssist = false;
        if (assistFrames > 0) startObservation(session);
        clearInput();
        started = true;
        view.publish(frame, height);
    }

    CompletableFuture<Void> changeMedia(MediaSlot slot, MediaFolder.Entry entry, ContentResolver resolver, File filesDir) {
        CompletableFuture<String> saved = slot == MediaSlot.DRIVE1 ? flushPausedDisk() : CompletableFuture.completedFuture(null);
        return saved.thenApplyAsync(error -> {
            if (error != null) throw new IllegalStateException(error);
            try {
                return slot.read(resolver, filesDir, model, entry);
            } catch (IOException | NoSuchAlgorithmException failure) {
                throw new CompletionException(failure);
            }
        }, DiskWorkingCopy.FILES).thenCompose(image -> whilePaused(session -> {
            replaceMedia(session, slot.nativeId, image.data, image.raw2d, image.copy != null);
            mountedFingerprints[slot.nativeId] = image.fingerprint;
            if (slot == MediaSlot.TAPE) tapeMounted = image.data != null;
            if (slot == MediaSlot.DRIVE1) {
                DiskWorkingCopy previous = diskCopy;
                diskCopy = image.copy;
                if (previous != null) DiskWorkingCopy.FILES.execute(previous::release);
            }
            return (Void) null;
        }).whenComplete((unused, failure) -> {
            if (failure != null && image.copy != null) DiskWorkingCopy.FILES.execute(image.copy::release);
        }));
    }

    synchronized CompletableFuture<String> close() {
        closed = true;
        notifyAll();
        return closedAndSaved;
    }

    @Override public void run() {
        long nativeSession = 0;
        AudioTrack audio = null;
        try {
            Process.setThreadPriority(Process.THREAD_PRIORITY_AUDIO);
            nativeSession = create(model.nativeId, ipl, font, font16, kanji, kanjiLevel2,
                    disk0.data, disk0.raw2d, disk1.data, disk1.raw2d, tape.data, tapeBoot, autoAssist);
            if (initialState != null) {
                applyState(nativeSession, initialState);
                initialState = null;
            }
            int[] pixels = new int[DisplayView.WIDTH * model.maxHeight];
            int[] frameHeight = new int[1];
            short[] pcm = new short[832];
            boolean requestedSound = false;
            int appliedVolume = -1;
            long nextFrame = System.nanoTime();
            long nextDiskSave = nextFrame + DISK_SAVE_NANOS;
            while (!closed) {
                if (!playing) {
                    if (audio != null) audio.release();
                    audio = null;
                    requestedSound = false;
                    queueDiskSave(nativeSession, true, false);
                    awaitPlayback(nativeSession);
                    nextFrame = System.nanoTime();
                    continue;
                }
                boolean allowSound = soundAllowed;
                if (allowSound != requestedSound) {
                    if (audio != null) audio.release();
                    audio = allowSound ? openAudio() : null;
                    appliedVolume = -1;
                    requestedSound = allowSound;
                    nextFrame = System.nanoTime();
                }

                int buttons;
                int key = 0;
                KeyboardState keyChange;
                if (manualAssistRequested) {
                    manualAssistRequested = false;
                    autoAssist = false;
                    startObservation(nativeSession);
                }
                synchronized (input) {
                    buttons = pad | pressedSinceFrame;
                    pressedSinceFrame = 0;
                    keyChange = keyboardChanges.pollFirst();
                    // Leave time for the keyboard sub-CPU to deliver each character.
                    if (keyDelay > 0) keyDelay--;
                    else if (!keys.isEmpty()) {
                        key = keys.removeFirst();
                        keyDelay = KEY_INTERVAL_FRAMES - 1;
                    }
                }
                int samples = step(nativeSession, buttons, key, keyChange == null ? NO_KEY_CHANGE : keyChange.heldKey,
                        keyChange == null ? 0 : keyChange.gameKeys, fastDisk, fastTape, pixels, frameHeight, pcm);
                if (tapeChanged != null && tapeMounted) updateTapeMounted(nativeSession);
                if (!started) started = hasStarted(nativeSession);
                if (started && autoAssist) {
                    int[] result = readInputAssist(nativeSession, true);
                    if (result != null) {
                        autoAssist = false;
                        assistComplete.accept(true, result);
                    }
                } else if (assistFrames > 0 && --assistFrames == 0) {
                    int[] result = readInputAssist(nativeSession, false);
                    if (result != null) assistComplete.accept(false, result);
                }
                pixels = view.publish(pixels, frameHeight[0]);
                if (diskCopy != null && System.nanoTime() >= nextDiskSave) {
                    queueDiskSave(nativeSession, false, false);
                    nextDiskSave = System.nanoTime() + DISK_SAVE_NANOS;
                }
                if (audio != null) {
                    int percent = volume;
                    if (percent != appliedVolume) {
                        audio.setVolume(percent / 100f);
                        appliedVolume = percent;
                    }
                    if (writeAudio(audio, pcm, samples)) continue;
                    audio.release();
                    audio = null;
                    nextFrame = System.nanoTime();
                    Log.w("SharpX1Pocket", "AudioTrack stopped accepting PSG samples");
                }

                // With sound, the AudioTrack queue paces emulation against the output device.
                // Keep the same nominal frame rate with a monotonic clock when sound is unavailable.
                nextFrame += FRAME_NANOS;
                long now = System.nanoTime();
                if (nextFrame < now - 2 * FRAME_NANOS) nextFrame = now;
                else if (nextFrame > now) LockSupport.parkNanos(nextFrame - now);
            }
        } catch (RuntimeException | InterruptedException error) {
            if (!closed) failure.accept(error.getMessage() == null ? error.getClass().getSimpleName() : error.getMessage());
        } finally {
            synchronized (this) {
                closed = true;
                if (pendingCommand != null) {
                    pendingCommand.result.completeExceptionally(new IllegalStateException("エミュレーションは終了しました。"));
                    pendingCommand = null;
                }
            }
            if (audio != null) audio.release();
            try {
                queueDiskSave(nativeSession, true, true);
            } finally {
                if (nativeSession != 0) destroy(nativeSession);
            }
        }
    }

    private void updateTapeMounted(long session) {
        boolean present = hasTape(session);
        if (tapeMounted != present) {
            tapeMounted = present;
            tapeChanged.run();
        }
    }

    private void awaitPlayback(long session) throws InterruptedException {
        while (true) {
            PausedCommand<?> command;
            synchronized (this) {
                while (!playing && !closed && pendingCommand == null) wait();
                if (playing || closed) return;
                command = pendingCommand;
                pendingCommand = null;
            }
            command.run(session);
        }
    }

    private CompletableFuture<String> queueDiskSave(long session, boolean flush, boolean finish) {
        DiskWorkingCopy copy = diskCopy;
        if (copy == null) {
            if (finish) closedAndSaved.complete(null);
            return CompletableFuture.completedFuture(null);
        }
        byte[] image = session == 0 ? null : changedDisk1(session);
        if (image == null && !flush && !diskSaveFailed) return CompletableFuture.completedFuture(null);
        return CompletableFuture.supplyAsync(() -> {
            String message = null;
            try {
                copy.save(image);
                diskSaveFailed = false;
            } catch (IOException | RuntimeException error) {
                message = "ディスクの保存に失敗しました。" + error.getMessage();
                if (!diskSaveFailed && !closed) saveFailure.accept(message);
                diskSaveFailed = true;
                Log.w("SharpX1Pocket", "Disk working copy could not be saved", error);
            } finally {
                if (finish) {
                    copy.release();
                    closedAndSaved.complete(message);
                }
            }
            return message;
        }, DiskWorkingCopy.FILES);
    }

    private static AudioTrack openAudio() {
        int minimum = AudioTrack.getMinBufferSize(RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT);
        if (minimum <= 0) {
            Log.w("SharpX1Pocket", "48 kHz mono PCM output is unavailable");
            return null;
        }
        AudioTrack audio = null;
        try {
            audio = new AudioTrack.Builder().setAudioAttributes(GAME_AUDIO)
                    .setAudioFormat(new AudioFormat.Builder().setSampleRate(RATE)
                            .setChannelMask(AudioFormat.CHANNEL_OUT_MONO)
                            .setEncoding(AudioFormat.ENCODING_PCM_16BIT).build())
                    .setBufferSizeInBytes(Math.max(minimum, 4 * 800 * Short.BYTES))
                    .setTransferMode(AudioTrack.MODE_STREAM).setSessionId(AudioManager.AUDIO_SESSION_ID_GENERATE).build();
            audio.setBufferSizeInFrames(Math.min(audio.getBufferCapacityInFrames(), 3 * RATE / 60));
            audio.play();
            Log.i("SharpX1Pocket", "PSG output started at 48000 Hz, AudioTrack session " + audio.getAudioSessionId());
            return audio;
        } catch (RuntimeException error) {
            if (audio != null) audio.release();
            Log.w("SharpX1Pocket", "Could not open the PSG audio output", error);
            return null;
        }
    }

    private boolean writeAudio(AudioTrack audio, short[] pcm, int samples) {
        long expires = System.nanoTime() + 100_000_000L;
        int offset = 0;
        while (offset < samples && playing && soundAllowed && !closed) {
            int written = audio.write(pcm, offset, samples - offset, AudioTrack.WRITE_NON_BLOCKING);
            if (written < 0) return false;
            if (written == 0) {
                if (System.nanoTime() >= expires) return false;
                LockSupport.parkNanos(1_000_000L);
            }
            offset += written;
        }
        return true;
    }

    private static native long create(int model, byte[] ipl, byte[] font, byte[] font16, byte[] kanji, byte[] kanjiLevel2,
                                      byte[] disk0, boolean raw2d0, byte[] disk1, boolean raw2d1, byte[] tape,
                                      boolean tapeBoot, boolean autoAssist);
    private static native void replaceMedia(long session, int slot, byte[] image, boolean raw2d, boolean writable);
    private static native boolean hasTape(long session);
    private static native boolean hasStarted(long session);
    private static native void beginInputAssist(long session);
    private static native int[] readInputAssist(long session, boolean initial);
    private static native byte[] saveState(long session);
    private static native int loadState(long session, byte[] state, int[] pixels);
    private static native int step(long session, int pad, int key, int heldKeyChange, int gameKeys, boolean fastDisk, boolean fastTape,
                                   int[] pixels, int[] frameHeight,
                                   short[] pcm);
    private static native byte[] changedDisk1(long session);
    private static native void destroy(long session);
}
