#include "media_files.hpp"
#include "windows_devices.hpp"

#include <functional>
#include <iostream>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {
constexpr unsigned clockHz = x1::Machine::clockHz;
constexpr int playfieldWidth = 512;

struct Capture {
    x1::Frame frame;
    std::vector<std::int16_t> pcm;
};

int shipCenterX(const x1::Frame& frame) {
    // Area 1 starts over green forest. The blue and cyan pixels near the bottom identify the ship.
    int total = 0;
    int count = 0;
    for (int y = 140; y < 183; ++y) {
        for (int x = 0; x < playfieldWidth; ++x) {
            const auto pixel = frame.pixels[y * frame.width + x];
            if (pixel == 0x0000ff || pixel == 0x00ffff) {
                total += x;
                ++count;
            }
        }
    }
    return count ? total / count : -1;
}

std::vector<int> attackPixels(const x1::Frame& frame) {
    std::vector<int> red;
    for (int y = 0; y < frame.height; ++y) {
        for (int x = 0; x < playfieldWidth; ++x) {
            const int position = y * frame.width + x;
            if (frame.pixels[position] == 0xff0000) red.push_back(position);
        }
    }
    return red;
}

bool differentAudio(const Capture& first, const Capture& second) {
    constexpr auto sampleCount = x1::Psg::sampleRate * 3 / 10;
    if (first.pcm.size() != sampleCount || second.pcm.size() != sampleCount) return false;
    const auto difference = std::inner_product(first.pcm.begin(), first.pcm.end(), second.pcm.begin(),
        std::int64_t{0}, std::plus<>{}, [](auto a, auto b) {
            const auto delta = std::int64_t(a) - b;
            return delta * delta;
        });
    return difference > std::int64_t(sampleCount) * 100 * 100;
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 5) throw std::invalid_argument("Expected IPL, 8x8 font, 8x16 font and Xevious D88 paths");
        const auto ipl = x1::test::readRom<x1::TurboIplRom>(argv[1]);
        const auto font = x1::test::readRom<x1::FontRom>(argv[2]);
        const auto font16 = x1::test::readRom<x1::Font16Rom>(argv[3]);
        const auto disk = x1::test::readDisk(argv[4]);
        const auto run = [&](std::optional<WORD> controls, x1::Byte key = 0, bool tapJoystick = false,
            unsigned inputMs = 22300) {
            x1::Machine machine(x1::Model::turbo30, ipl, font, &font16);
            machine.mountDisk(disk);
            machine.runUntil(20ull * clockHz);
            machine.enableAudio();
            if (controls) {
                machine.setHeldKey(' ');
                machine.runUntil(20ull * clockHz + clockHz / 10);
                machine.setHeldKey(0);
            }
            const auto inputCycle = std::uint64_t(inputMs) * clockHz / 1000;
            machine.runUntil(inputCycle);
            machine.takeAudio();
            if (controls) {
                XINPUT_GAMEPAD gamepad{};
                gamepad.wButtons = *controls;
                machine.setJoystick(0, x1::WindowsGamepad::joystickButtons(gamepad));
            }
            if (key == ' ') {
                machine.setHeldKey(' ');
                machine.runUntil(inputCycle + clockHz / 10);
                machine.setHeldKey(0);
            } else {
                machine.pressKey(key);
            }
            if (tapJoystick) {
                machine.runUntil(inputCycle + clockHz / 60);
                machine.setJoystick(0, 0);
            }
            machine.runUntil(inputCycle + 3ull * clockHz / 10);
            return Capture{machine.renderFrame(), machine.takeAudio()};
        };

        const auto title = run(std::nullopt);
        const auto neutral = run(0);
        const auto right = run(XINPUT_GAMEPAD_DPAD_RIGHT);
        const auto zapper = run(XINPUT_GAMEPAD_A);
        const auto blaster = run(XINPUT_GAMEPAD_B);
        if (shipCenterX(title.frame) >= 0 || shipCenterX(neutral.frame) < 0) {
            throw std::runtime_error("START did not switch from the title to Area 1");
        }
        if (shipCenterX(right.frame) < shipCenterX(neutral.frame) + 16) {
            throw std::runtime_error("Joystick right did not move the ship");
        }
        const auto rightAfterStart = run(XINPUT_GAMEPAD_DPAD_RIGHT, ' ');
        if (shipCenterX(rightAfterStart.frame) < shipCenterX(neutral.frame) + 16) {
            throw std::runtime_error("Joystick movement did not resume after releasing START during Area 1");
        }
        const auto zapperPixels = attackPixels(zapper.frame);
        const auto blasterPixels = attackPixels(blaster.frame);
        if (!attackPixels(neutral.frame).empty() || zapperPixels.empty() || blasterPixels.empty()
            || zapperPixels == blasterPixels) {
            throw std::runtime_error("Gamepad A/B did not produce distinct attacks during Area 1");
        }
        // Compare short presses once both attacks respond to a single frame of input.
        constexpr unsigned attackTapMs = 22600;
        const auto tapZapper = attackPixels(run(XINPUT_GAMEPAD_A, 0, true, attackTapMs).frame);
        const auto tapBlaster = attackPixels(run(XINPUT_GAMEPAD_B, 0, true, attackTapMs).frame);
        const auto keyZapper = attackPixels(run(0, 'X', false, attackTapMs).frame);
        const auto keyBlaster = attackPixels(run(0, 'Z', false, attackTapMs).frame);
        if (tapZapper.empty() || tapBlaster.empty() || tapZapper != keyZapper || tapBlaster != keyBlaster) {
            throw std::runtime_error("Gamepad A/B did not match Xevious's Zapper/Blaster keys X/Z");
        }
        if (!differentAudio(zapper, neutral) || !differentAudio(blaster, neutral)
            || !differentAudio(zapper, blaster)) {
            throw std::runtime_error("PSG output did not change distinctly for both triggers");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
