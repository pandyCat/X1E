#include "windows_devices.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace x1 {

Byte WindowsGamepad::joystickButtons(const XINPUT_GAMEPAD& gamepad) {
    constexpr WORD dpadMask = XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_DOWN
        | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_DPAD_RIGHT;
    const auto buttons = gamepad.wButtons;
    Byte pressed = 0;
    if (buttons & dpadMask) {
        if (buttons & XINPUT_GAMEPAD_DPAD_UP) pressed |= joyUp;
        if (buttons & XINPUT_GAMEPAD_DPAD_DOWN) pressed |= joyDown;
        if (buttons & XINPUT_GAMEPAD_DPAD_LEFT) pressed |= joyLeft;
        if (buttons & XINPUT_GAMEPAD_DPAD_RIGHT) pressed |= joyRight;
    } else {
        constexpr auto deadzone = XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
        if (gamepad.sThumbLY > deadzone) pressed |= joyUp;
        if (gamepad.sThumbLY < -deadzone) pressed |= joyDown;
        if (gamepad.sThumbLX < -deadzone) pressed |= joyLeft;
        if (gamepad.sThumbLX > deadzone) pressed |= joyRight;
    }
    // Xevious reads trigger 2 as Zapper (X) and trigger 1 as Blaster (Z).
    if (buttons & XINPUT_GAMEPAD_A) pressed |= joyTrigger2;
    if (buttons & XINPUT_GAMEPAD_B) pressed |= joyTrigger1;
    return pressed;
}

bool WindowsGamepad::poll(Machine& machine) {
    XINPUT_STATE input{};
    DWORD slot = 0;
    while (slot < XUSER_MAX_COUNT && XInputGetState(slot, &input) != ERROR_SUCCESS) ++slot;
    if (slot == XUSER_MAX_COUNT) {
        clear(machine);
        return false;
    }

    machine.setJoystick(0, joystickButtons(input.Gamepad));
    const bool start = (input.Gamepad.wButtons & XINPUT_GAMEPAD_START) != 0;
    if (start != startHeld_) machine.setHeldKey(start ? ' ' : 0);
    startHeld_ = start;
    return true;
}

void WindowsGamepad::clear(Machine& machine) {
    machine.setJoystick(0, 0);
    if (startHeld_) machine.setHeldKey(0);
    startHeld_ = false;
}

WindowsAudio::~WindowsAudio() { close(); }

bool WindowsAudio::open(HWND window) {
    if (active()) return true;
    WAVEFORMATEX format{};
    format.wFormatTag = WAVE_FORMAT_PCM;
    format.nChannels = 1;
    format.nSamplesPerSec = Psg::sampleRate;
    format.wBitsPerSample = 16;
    format.nBlockAlign = sizeof(std::int16_t);
    format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    HWAVEOUT device{};
    if (waveOutOpen(&device, WAVE_MAPPER, &format, reinterpret_cast<DWORD_PTR>(window), 0,
        window ? CALLBACK_WINDOW : CALLBACK_NULL) != MMSYSERR_NOERROR) return false;
    device_ = device;
    return true;
}

void WindowsAudio::close() {
    if (!active()) return;
    waveOutReset(device_);
    for (auto& buffer : buffers_) {
        if (buffer.header.dwFlags & WHDR_PREPARED) {
            waveOutUnprepareHeader(device_, &buffer.header, sizeof(WAVEHDR));
        }
    }
    waveOutClose(device_);
    device_ = nullptr;
}

void WindowsAudio::submit(std::vector<std::int16_t> samples) {
    if (samples.empty()) return;
    if (!active()) throw std::logic_error("Windows audio device is closed");
    const auto buffer = std::find_if(buffers_.begin(), buffers_.end(), [](const auto& entry) {
        return (entry.header.dwFlags & WHDR_PREPARED) == 0;
    });
    if (buffer == buffers_.end()) throw std::logic_error("No free Windows audio buffer");
    buffer->samples = std::move(samples);
    buffer->header = {};
    buffer->header.lpData = reinterpret_cast<LPSTR>(buffer->samples.data());
    buffer->header.dwBufferLength = DWORD(buffer->samples.size() * sizeof(std::int16_t));
    if (waveOutPrepareHeader(device_, &buffer->header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR
        || waveOutWrite(device_, &buffer->header, sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
        throw std::runtime_error("Could not queue PSG audio on the Windows output device");
    }
}

unsigned WindowsAudio::reclaim() {
    if (!active()) return 0;
    unsigned count = 0;
    for (auto& buffer : buffers_) {
        constexpr DWORD finished = WHDR_PREPARED | WHDR_DONE;
        if ((buffer.header.dwFlags & finished) == finished
            && waveOutUnprepareHeader(device_, &buffer.header, sizeof(WAVEHDR)) == MMSYSERR_NOERROR) {
            ++count;
        }
    }
    return count;
}

}  // namespace x1
