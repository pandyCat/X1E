#include "machine.hpp"

#include <jni.h>

#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>

namespace {
struct Session {
    Session(x1::Model model, std::span<const x1::Byte> ipl, const x1::FontRom& font, const x1::Font16Rom* font16,
        std::span<const x1::Byte> kanji, std::span<const x1::Byte> kanjiLevel2)
        : machine(std::make_unique<x1::Machine>(model, ipl, font, font16, kanji, kanjiLevel2)) {}
    std::unique_ptr<x1::Machine> machine;
    std::uint64_t frameOrigin{}, tick{};
    std::uint64_t disk1Revision{};
};

template <typename Rom>
Rom readRom(JNIEnv* env, jbyteArray bytes) {
    Rom rom{};
    if (env->GetArrayLength(bytes) != jsize(rom.size())) {
        throw std::invalid_argument("Incorrect ROM size");
    }
    env->GetByteArrayRegion(bytes, 0, jsize(rom.size()), reinterpret_cast<jbyte*>(rom.data()));
    return rom;
}

void report(JNIEnv* env, const std::exception& error) {
    if (!env->ExceptionCheck()) env->ThrowNew(env->FindClass("java/lang/IllegalStateException"), error.what());
}

std::vector<x1::Byte> readMedia(JNIEnv* env, jbyteArray image) {
    std::vector<x1::Byte> bytes(env->GetArrayLength(image));
    env->GetByteArrayRegion(image, 0, jsize(bytes.size()), reinterpret_cast<jbyte*>(bytes.data()));
    return bytes;
}

jbyteArray stateBytes(JNIEnv* env, std::span<const x1::Byte> bytes) {
    jbyteArray result = env->NewByteArray(jsize(bytes.size()));
    if (result) env->SetByteArrayRegion(result, 0, jsize(bytes.size()), reinterpret_cast<const jbyte*>(bytes.data()));
    return result;
}

jint publishFrame(JNIEnv* env, const x1::Machine& machine, jintArray pixels) {
    auto frame = machine.renderFrame();
    if (frame.width != 640 || frame.pixels.size() > std::size_t(env->GetArrayLength(pixels))) {
        throw std::logic_error("Unexpected X1 frame size");
    }
    for (auto& pixel : frame.pixels) pixel |= 0xff000000;
    env->SetIntArrayRegion(pixels, 0, jsize(frame.pixels.size()), reinterpret_cast<const jint*>(frame.pixels.data()));
    return frame.height;
}

bool mountDisk(JNIEnv* env, x1::Machine& machine, jbyteArray disk, bool raw2d, unsigned drive,
    x1::DiskAccess access = x1::DiskAccess::readOnly, bool boot = true) {
    const auto bytes = readMedia(env, disk);
    if (env->ExceptionCheck()) return false;
    const bool keepImage = access == x1::DiskAccess::sessionWrite;
    machine.mountDisk(raw2d ? x1::DiskImage::fromRaw2D(bytes, keepImage) : x1::DiskImage::fromD88(bytes, keepImage),
        drive, access, boot);
    return true;
}
}

extern "C" JNIEXPORT jlong JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_create(JNIEnv* env, jclass, jint modelId, jbyteArray ipl, jbyteArray font,
    jbyteArray font16, jbyteArray kanji, jbyteArray kanjiLevel2,
    jbyteArray disk0, jboolean raw2d0, jbyteArray disk1, jboolean raw2d1,
    jbyteArray tape, jboolean tapeBoot, jboolean autoAssist) {
    try {
        if (modelId != 0 && modelId != 1) throw std::invalid_argument("Unsupported X1 model");
        const auto model = modelId == 0 ? x1::Model::x1ck : x1::Model::turbo30;
        const auto ank = readRom<x1::FontRom>(env, font);
        std::optional<x1::Font16Rom> ank16;
        if (font16) ank16 = readRom<x1::Font16Rom>(env, font16);
        std::vector<x1::Byte> kanjiChips;
        if (kanji) {
            if (env->GetArrayLength(kanji) != x1::KanjiRom::size) {
                throw std::invalid_argument("Expected four 32 KiB kanji ROMs");
            }
            kanjiChips = readMedia(env, kanji);
        }
        std::vector<x1::Byte> level2;
        if (kanjiLevel2) {
            if (env->GetArrayLength(kanjiLevel2) != x1::KanjiRom::level2PackedSize) {
                throw std::invalid_argument("Expected a 306176-byte level 2 kanji ROM");
            }
            level2 = readMedia(env, kanjiLevel2);
        }
        if (env->ExceptionCheck()) return 0;
        std::unique_ptr<Session> session;
        if (model == x1::Model::x1ck) {
            session = std::make_unique<Session>(model, readRom<x1::IplRom>(env, ipl), ank, nullptr, kanjiChips, level2);
        } else {
            session = std::make_unique<Session>(model, readRom<x1::TurboIplRom>(env, ipl), ank,
                ank16 ? &*ank16 : nullptr, kanjiChips, level2);
        }
        if (env->ExceptionCheck()) return 0;
        if (tape) {
            if (model != x1::Model::x1ck) throw std::invalid_argument("Tape boot requires X1Ck");
            const auto bytes = readMedia(env, tape);
            if (env->ExceptionCheck()) return 0;
            session->machine->mountTape(bytes, tapeBoot == JNI_TRUE);
        }
        if (disk0 && !mountDisk(env, *session->machine, disk0, raw2d0 == JNI_TRUE, 0,
            x1::DiskAccess::readOnly, tapeBoot != JNI_TRUE)) return 0;
        const auto drive1Access = model == x1::Model::x1ck ? x1::DiskAccess::sessionWrite : x1::DiskAccess::readOnly;
        if (disk1 && !mountDisk(env, *session->machine, disk1, raw2d1 == JNI_TRUE, 1, drive1Access)) return 0;
        if (autoAssist == JNI_TRUE) session->machine->armInitialInputAssist();
        return reinterpret_cast<jlong>(session.release());
    } catch (const std::exception& error) {
        report(env, error);
        return 0;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_replaceMedia(JNIEnv* env, jclass, jlong handle, jint slot,
    jbyteArray image, jboolean raw2d, jboolean writable) {
    try {
        auto& session = *reinterpret_cast<Session*>(handle);
        if (slot == 2 && session.machine->model() == x1::Model::x1ck) {
            if (image) {
                const auto bytes = readMedia(env, image);
                if (!env->ExceptionCheck()) session.machine->mountTape(bytes, false);
            } else {
                session.machine->ejectTape();
            }
            return;
        }
        if (slot < 0 || slot > 1) throw std::invalid_argument("Unsupported media slot");
        const auto access = writable == JNI_TRUE ? x1::DiskAccess::sessionWrite : x1::DiskAccess::readOnly;
        if (image) {
            if (!mountDisk(env, *session.machine, image, raw2d == JNI_TRUE, unsigned(slot), access, false)) return;
        } else {
            session.machine->ejectDisk(unsigned(slot));
        }
        if (slot == 1) session.disk1Revision = 0;
    } catch (const std::exception& error) {
        report(env, error);
    }
}

extern "C" JNIEXPORT jboolean JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_hasTape(JNIEnv*, jclass, jlong handle) {
    return reinterpret_cast<Session*>(handle)->machine->mountedTape();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_hasStarted(JNIEnv*, jclass, jlong handle) {
    return reinterpret_cast<Session*>(handle)->machine->programStarted();
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_saveState(JNIEnv* env, jclass, jlong handle) {
    try {
        const auto data = reinterpret_cast<Session*>(handle)->machine->saveState();
        return stateBytes(env, data);
    } catch (const std::exception& error) {
        report(env, error);
        return nullptr;
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_loadState(JNIEnv* env, jclass, jlong handle, jbyteArray image, jintArray pixels) {
    try {
        auto& session = *reinterpret_cast<Session*>(handle);
        const auto bytes = readMedia(env, image);
        if (env->ExceptionCheck()) return 0;
        auto candidate = session.machine->restoreState(bytes);
        const auto height = publishFrame(env, *candidate, pixels);
        if (env->ExceptionCheck()) return 0;
        session.frameOrigin = candidate->cycles();
        session.tick = 0;
        // A restored writable disk starts at revision zero. Only subsequent writes are persisted.
        session.disk1Revision = 0;
        session.machine = std::move(candidate);
        return height;
    } catch (const std::exception& error) {
        report(env, error);
        return 0;
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_step(JNIEnv* env, jclass, jlong handle, jint pad, jint key,
    jint heldKeyChange, jint gameKeys, jboolean fastDisk, jboolean fastTape,
    jintArray pixels, jintArray frameHeight, jshortArray pcm) {
    try {
        auto& session = *reinterpret_cast<Session*>(handle);
        auto& machine = *session.machine;
        machine.setJoystick(0, static_cast<x1::Byte>(pad));
        if (key) machine.pressKey(static_cast<x1::Byte>(key));
        // Gamepad encodes function keys and keypad digits above the byte range.
        constexpr jint functionKeyBase = 0x100;
        constexpr jint keypadDigitBase = 0x200;
        if (heldKeyChange >= keypadDigitBase + '*' && heldKeyChange <= keypadDigitBase + '9') {
            machine.setHeldKey(static_cast<x1::Byte>(heldKeyChange - keypadDigitBase), true);
        } else if (heldKeyChange > functionKeyBase && heldKeyChange <= functionKeyBase + 10) {
            machine.setHeldFunctionKey(unsigned(heldKeyChange - functionKeyBase));
        } else if (heldKeyChange >= 0 && heldKeyChange < functionKeyBase) {
            machine.setHeldKey(static_cast<x1::Byte>(heldKeyChange));
        }
        if (heldKeyChange >= 0) machine.setGameKeys(static_cast<x1::GameKeyMask>(gameKeys));
        std::vector<std::int16_t> samples;
        auto speed = fastDisk == JNI_TRUE ? x1::FastLoad::disk : x1::FastLoad::off;
        if (fastTape == JNI_TRUE && machine.model() == x1::Model::x1ck) speed = speed | x1::FastLoad::tapeBoot;
        if (machine.runFastLoad(speed)) {
            session.frameOrigin = machine.cycles();
            session.tick = 0;
            // Feed AudioTrack one frame of silence to keep the host pacing stable.
            samples.resize(x1::Psg::sampleRate / 60);
        } else {
            machine.enableAudio();
            machine.runUntil(session.frameOrigin + ++session.tick * x1::Machine::clockHz / 60);
            samples = machine.takeAudio();
        }
        if (samples.size() > std::size_t(env->GetArrayLength(pcm))) throw std::logic_error("PCM buffer is too small");
        env->SetShortArrayRegion(pcm, 0, jsize(samples.size()), samples.data());

        const jint height = publishFrame(env, machine, pixels);
        env->SetIntArrayRegion(frameHeight, 0, 1, &height);
        return jint(samples.size());
    } catch (const std::exception& error) {
        report(env, error);
        return 0;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_beginInputAssist(JNIEnv* env, jclass, jlong handle) {
    try {
        reinterpret_cast<Session*>(handle)->machine->startInputAssist();
    } catch (const std::exception& error) {
        report(env, error);
    }
}

extern "C" JNIEXPORT jintArray JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_readInputAssist(JNIEnv* env, jclass, jlong handle, jboolean initial) {
    auto& machine = *reinterpret_cast<Session*>(handle)->machine;
    const auto assist = initial == JNI_TRUE ? machine.takeInitialInputAssist() : machine.finishInputAssist();
    if (!assist) return nullptr;
    std::array<jint, 258> data{};
    data[0] = (assist->keyboardRead ? 1 : 0) | (assist->joystickRead ? 2 : 0) | (assist->joystickUsed ? 4 : 0)
        | (assist->keyboardInterruptEnabled ? 8 : 0);
    data[1] = jint(assist->gameKeys);
    jsize size = 2;
    for (unsigned code = 0; code < assist->keyCodes.size(); ++code) {
        if (assist->keyCodes.test(code)) data[size++] = jint(code);
    }
    auto result = env->NewIntArray(size);
    if (result) env->SetIntArrayRegion(result, 0, size, data.data());
    return result;
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_changedDisk1(JNIEnv* env, jclass, jlong handle) {
    auto& session = *reinterpret_cast<Session*>(handle);
    const auto* disk = session.machine->mountedDisk(1);
    if (!disk || disk->imageRevision() == session.disk1Revision) return nullptr;
    const auto image = disk->image();
    jbyteArray bytes = env->NewByteArray(jsize(image.size()));
    if (!bytes) return nullptr;
    env->SetByteArrayRegion(bytes, 0, jsize(image.size()), reinterpret_cast<const jbyte*>(image.data()));
    if (!env->ExceptionCheck()) session.disk1Revision = disk->imageRevision();
    return bytes;
}

extern "C" JNIEXPORT void JNICALL
Java_jp_sharpx1pocket_emulator_Emulation_destroy(JNIEnv*, jclass, jlong handle) {
    delete reinterpret_cast<Session*>(handle);
}
