#include "machine.hpp"
#include "firmware.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include <emscripten/emscripten.h>

namespace {
constexpr unsigned framesPerSecond = 60;

std::unique_ptr<x1::Machine> machine;
x1::Frame frame;
std::vector<std::int16_t> samples;
std::string error;
std::uint64_t frameOrigin{};
std::uint64_t tick{};
bool tapeBoot{};
bool audioEnabled{};

void useMachine(std::unique_ptr<x1::Machine> candidate, bool fromTape = false) {
    machine = std::move(candidate);
    frameOrigin = tick = 0;
    tapeBoot = fromTape;
    audioEnabled = false;
}

enum StepResult { stepFailed, normalFrame, acceleratedFrame };

StepResult step(unsigned frames, x1::Byte joystick, x1::FastLoad speed) {
    try {
        machine->setJoystick(0, joystick);
        const bool accelerated = speed != x1::FastLoad::off && machine->runFastLoad(speed);
        if (accelerated) {
            frameOrigin = machine->cycles();
            tick = 0;
        } else {
            if (audioEnabled) machine->enableAudio();
            tick += frames;
            machine->runUntil(frameOrigin + tick * x1::Machine::clockHz / framesPerSecond);
        }
        samples = machine->takeAudio();
        frame = machine->renderFrame();
        for (auto& pixel : frame.pixels) {
            // The core returns 0xRRGGBB. Canvas takes R, G, B, A bytes.
            pixel = 0xff000000u | ((pixel & 0xffu) << 16) | (pixel & 0xff00u) | (pixel >> 16);
        }
        return accelerated ? acceleratedFrame : normalFrame;
    } catch (const std::exception& exception) {
        error = exception.what();
        return stepFailed;
    }
}
}

extern "C" {

EMSCRIPTEN_KEEPALIVE const char* x1_error() {
    return error.c_str();
}

EMSCRIPTEN_KEEPALIVE bool x1_start(const x1::Byte* disk, std::size_t diskSize) {
    try {
        auto candidate = std::make_unique<x1::Machine>(webIpl, webFont);
        candidate->mountDisk(x1::DiskImage::fromD88({disk, diskSize}));
        useMachine(std::move(candidate));
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

#ifdef X1_WEB_INTERACTIVE
enum class MediaType : unsigned { empty, d88, raw2d, tap };

EMSCRIPTEN_KEEPALIVE bool x1_start_media(x1::Model model, const x1::Byte* first, std::size_t firstSize, MediaType firstType,
    const x1::Byte* second, std::size_t secondSize, MediaType secondType) {
    try {
        static constexpr auto turboIpl = [] {
            // The loader starts at zero and fits in the turbo's larger IPL window.
            x1::TurboIplRom ipl{};
            std::ranges::copy(webIpl, ipl.begin());
            return ipl;
        }();
        if (model != x1::Model::x1ck && model != x1::Model::turbo30) {
            throw std::runtime_error("Unsupported machine model");
        }
        const bool fromTape = firstType == MediaType::tap ||
            (firstType == MediaType::empty && secondType == MediaType::tap);
        const auto ipl = model == x1::Model::turbo30 ? std::span<const x1::Byte>(turboIpl) :
            std::span<const x1::Byte>(webIpl);
        auto candidate = std::make_unique<x1::Machine>(model, ipl, webFont);
        const std::array<std::span<const x1::Byte>, 2> media{{{first, firstSize}, {second, secondSize}}};
        const std::array kinds{firstType, secondType};
        for (unsigned slot = 0; slot < media.size(); ++slot) {
            switch (kinds[slot]) {
            case MediaType::empty:
                break;
            case MediaType::d88:
                candidate->mountDisk(x1::DiskImage::fromD88(media[slot]), slot);
                break;
            case MediaType::raw2d:
                candidate->mountDisk(x1::DiskImage::fromRaw2D(media[slot]), slot);
                break;
            case MediaType::tap:
                if (model != x1::Model::x1ck) throw std::runtime_error("TAP requires X1Ck");
                if (candidate->mountedTape()) throw std::runtime_error("TAP: X1Ck has one cassette deck");
                candidate->mountTape(media[slot], fromTape);
                break;
            default:
                throw std::runtime_error("Unsupported media type");
            }
        }
        useMachine(std::move(candidate), fromTape);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

EMSCRIPTEN_KEEPALIVE void x1_key(x1::Byte key, bool numericKeypad) {
    if (machine) machine->setHeldKey(key, numericKeypad);
}

EMSCRIPTEN_KEEPALIVE void x1_function_key(unsigned number) {
    if (machine) machine->setHeldFunctionKey(number);
}

EMSCRIPTEN_KEEPALIVE int x1_step_with_fast_load(unsigned frames, x1::Byte joystick, bool fastDisk, bool fastTape) {
    auto speed = fastDisk ? x1::FastLoad::disk : x1::FastLoad::off;
    if (fastTape) {
        speed = speed | (tapeBoot && !machine->programStarted() ? x1::FastLoad::tapeBoot : x1::FastLoad::tape);
    }
    return step(frames, joystick, speed);
}
#else
EMSCRIPTEN_KEEPALIVE bool x1_step(unsigned frames, x1::Byte joystick) {
    return step(frames, joystick, x1::FastLoad::off) != stepFailed;
}
#endif

EMSCRIPTEN_KEEPALIVE void x1_enable_audio() {
    audioEnabled = true;
}

EMSCRIPTEN_KEEPALIVE bool x1_program_started() {
    return machine && machine->programStarted();
}

EMSCRIPTEN_KEEPALIVE int x1_frame_width() { return frame.width; }
EMSCRIPTEN_KEEPALIVE int x1_frame_height() { return frame.height; }
EMSCRIPTEN_KEEPALIVE const std::uint32_t* x1_frame_pixels() { return frame.pixels.data(); }
EMSCRIPTEN_KEEPALIVE unsigned x1_audio_rate() { return x1::Psg::sampleRate; }
EMSCRIPTEN_KEEPALIVE std::size_t x1_audio_length() { return samples.size(); }
EMSCRIPTEN_KEEPALIVE const std::int16_t* x1_audio_samples() { return samples.data(); }

}
