#pragma once

#include "z80.hpp"

#include <array>
#include <vector>

namespace x1 {

enum JoystickButton : Byte {
    joyUp = 0x01, joyDown = 0x02, joyLeft = 0x04, joyRight = 0x08,
    joyTrigger1 = 0x20, joyTrigger2 = 0x40,
};

class Psg {
public:
    static constexpr unsigned sampleRate = 48'000;

    explicit Psg(unsigned cpuClock) : cpuClock_(cpuClock) {}

    void select(Byte value) { selected_ = value & 15; }
    Byte read() const;
    bool readingJoystick() const;
    void write(Byte value, std::uint64_t cycles);
    void setJoystick(unsigned port, Byte pressed);
    void enableAudio(std::uint64_t cycles);
    void disableAudio();
    std::vector<std::int16_t> takeAudio(std::uint64_t cycles);

private:
    friend class StateCodec;

    const unsigned cpuClock_;
    std::array<Byte, 16> registers_{};
    std::array<Byte, 2> joystick_{0xff, 0xff};
    std::array<unsigned, 3> toneCounters_{};
    std::array<bool, 3> toneHigh_{true, true, true};
    unsigned noiseCounter_{}, envelopeCounter_{}, envelopeLevel_{}, envelopeStep_{};
    std::uint32_t noiseRegister_{1};
    Byte selected_{};
    bool envelopeAttack_{}, envelopeHolding_{true}, audioEnabled_{};
    std::vector<std::int16_t> samples_;
    std::uint64_t time_{}, nextTick_{}, nextSample_{};
    std::int64_t sampleArea_{};
    int level_{};
    float dc_{};

    void advance(std::uint64_t cycles);
    void tick();
    void stepEnvelope();
    int mix() const;
};

}  // namespace x1
