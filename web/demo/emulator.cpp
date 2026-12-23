#include "machine.hpp"
#include "firmware.hpp"

#include <exception>
#include <memory>
#include <string>
#include <utility>

#include <emscripten/emscripten.h>

namespace {
constexpr unsigned framesPerSecond = 60;

std::unique_ptr<x1::Machine> machine;
x1::Frame frame;
std::vector<std::int16_t> samples;
std::string error;
std::uint64_t tick{};
}

extern "C" {

EMSCRIPTEN_KEEPALIVE const char* x1_error() {
    return error.c_str();
}

EMSCRIPTEN_KEEPALIVE bool x1_start(const x1::Byte* disk, std::size_t diskSize) {
    try {
        auto candidate = std::make_unique<x1::Machine>(webIpl, webFont);
        candidate->mountDisk(x1::DiskImage::fromD88({disk, diskSize}));
        machine = std::move(candidate);
        tick = 0;
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

EMSCRIPTEN_KEEPALIVE void x1_enable_audio() {
    if (machine) machine->enableAudio();
}

EMSCRIPTEN_KEEPALIVE bool x1_program_started() {
    return machine && machine->programStarted();
}

EMSCRIPTEN_KEEPALIVE bool x1_step(unsigned frames, x1::Byte joystick) {
    try {
        machine->setJoystick(0, joystick);
        tick += frames;
        machine->runUntil(tick * x1::Machine::clockHz / framesPerSecond);
        samples = machine->takeAudio();
        frame = machine->renderFrame();
        for (auto& pixel : frame.pixels) {
            // The core returns 0xRRGGBB. Canvas takes R, G, B, A bytes.
            pixel = 0xff000000u | ((pixel & 0xffu) << 16) | (pixel & 0xff00u) | (pixel >> 16);
        }
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}

EMSCRIPTEN_KEEPALIVE int x1_frame_width() { return frame.width; }
EMSCRIPTEN_KEEPALIVE int x1_frame_height() { return frame.height; }
EMSCRIPTEN_KEEPALIVE const std::uint32_t* x1_frame_pixels() { return frame.pixels.data(); }
EMSCRIPTEN_KEEPALIVE unsigned x1_audio_rate() { return x1::Psg::sampleRate; }
EMSCRIPTEN_KEEPALIVE std::size_t x1_audio_length() { return samples.size(); }
EMSCRIPTEN_KEEPALIVE const std::int16_t* x1_audio_samples() { return samples.data(); }

}
