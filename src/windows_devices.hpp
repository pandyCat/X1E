#pragma once

#include "machine.hpp"

#include <windows.h>
#include <mmsystem.h>
#include <xinput.h>

#include <vector>

namespace x1 {

class WindowsGamepad {
public:
    static Byte joystickButtons(const XINPUT_GAMEPAD& gamepad);
    bool poll(Machine& machine);
    void clear(Machine& machine);
    bool startHeld() const { return startHeld_; }

private:
    bool startHeld_{};
};

class WindowsAudio {
public:
    static constexpr unsigned queueDepth = 3;

    WindowsAudio() = default;
    ~WindowsAudio();
    WindowsAudio(const WindowsAudio&) = delete;
    WindowsAudio& operator=(const WindowsAudio&) = delete;

    bool open(HWND window);
    bool active() const { return device_ != nullptr; }
    void close();
    void submit(std::vector<std::int16_t> samples);
    unsigned reclaim();

private:
    struct Buffer {
        WAVEHDR header{};
        std::vector<std::int16_t> samples;
    };

    HWAVEOUT device_{};
    std::array<Buffer, queueDepth> buffers_;
};

}  // namespace x1
