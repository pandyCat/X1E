#include "psg.hpp"

#include <algorithm>
#include <utility>

namespace x1 {
namespace {
// X1 clocks the AY at half the CPU clock. Its tone counters tick at AY / 8.
constexpr unsigned tickInterval = 16 * Psg::sampleRate;
constexpr std::array<Byte, 16> masks{
    0xff, 0x0f, 0xff, 0x0f, 0xff, 0x0f, 0x1f, 0xff,
    0x1f, 0x1f, 0x1f, 0xff, 0xff, 0x0f, 0xff, 0xff,
};
constexpr std::array<int, 16> gain{
    0, 70, 100, 141, 199, 281, 398, 562, 794, 1122, 1585, 2239, 3162, 4467, 6310, 8913,
};
}

void Psg::setJoystick(unsigned port, Byte pressed) {
    if (port < joystick_.size()) joystick_[port] = Byte(~(pressed & 0x6f));
}

bool Psg::readingJoystick() const {
    return selected_ >= 14 && (registers_[7] & (1u << (selected_ - 8))) == 0;
}

Byte Psg::read() const {
    return readingJoystick() ? joystick_[selected_ - 14] : registers_[selected_];
}

void Psg::write(Byte value, std::uint64_t cycles) {
    if (selected_ < 14) advance(cycles);
    registers_[selected_] = value & masks[selected_];
    if (selected_ == 13) {
        envelopeCounter_ = envelopeStep_ = 0;
        envelopeAttack_ = (value & 4) != 0;
        envelopeHolding_ = false;
        envelopeLevel_ = envelopeAttack_ ? 0 : 15;
    }
    if (selected_ < 14) level_ = mix();
}

void Psg::enableAudio(std::uint64_t cycles) {
    if (audioEnabled_) return;
    audioEnabled_ = true;
    // Time is measured in CPU cycles multiplied by sampleRate to keep sample boundaries exact.
    time_ = cycles * sampleRate;
    nextTick_ = (time_ / tickInterval + 1) * tickInterval;
    nextSample_ = time_ + cpuClock_;
    level_ = mix();
}

void Psg::disableAudio() {
    audioEnabled_ = false;
    samples_.clear();
    sampleArea_ = 0;
    dc_ = 0;
}

std::vector<std::int16_t> Psg::takeAudio(std::uint64_t cycles) {
    advance(cycles);
    return std::exchange(samples_, {});
}

void Psg::advance(std::uint64_t cycles) {
    if (!audioEnabled_) return;
    const auto target = cycles * sampleRate;
    while (time_ < target) {
        const auto end = std::min({target, nextTick_, nextSample_});
        sampleArea_ += std::int64_t(end - time_) * level_;
        time_ = end;
        if (time_ == nextSample_) {
            const auto average = float(sampleArea_) / float(cpuClock_);
            // The audio output is AC-coupled. Remove the DAC's DC offset.
            dc_ += (average - dc_) * 0.0039f;
            samples_.push_back(static_cast<std::int16_t>(average - dc_));
            sampleArea_ = 0;
            nextSample_ += cpuClock_;
        }
        if (time_ == nextTick_) {
            tick();
            level_ = mix();
            nextTick_ += tickInterval;
        }
    }
}

void Psg::tick() {
    for (unsigned channel = 0; channel < toneHigh_.size(); ++channel) {
        const auto period = unsigned(registers_[channel * 2]) | (unsigned(registers_[channel * 2 + 1]) << 8);
        if (++toneCounters_[channel] >= std::max(1u, period)) {
            toneCounters_[channel] = 0;
            toneHigh_[channel] = !toneHigh_[channel];
        }
    }

    if (++noiseCounter_ >= 2 * std::max(1u, unsigned(registers_[6]))) {
        noiseCounter_ = 0;
        const auto feedback = (noiseRegister_ ^ (noiseRegister_ >> 3)) & 1;
        noiseRegister_ = (noiseRegister_ >> 1) | (feedback << 16);
    }

    const auto envelopePeriod = unsigned(registers_[11]) | (unsigned(registers_[12]) << 8);
    if (!envelopeHolding_ && ++envelopeCounter_ >= std::max(1u, 2 * envelopePeriod)) {
        envelopeCounter_ = 0;
        stepEnvelope();
    }
}

void Psg::stepEnvelope() {
    if (++envelopeStep_ == 16) {
        const auto shape = registers_[13];
        if (!(shape & 8)) {
            envelopeLevel_ = 0;
            envelopeHolding_ = true;
            return;
        }
        if (shape & 2) envelopeAttack_ = !envelopeAttack_;
        if (shape & 1) {
            envelopeLevel_ = envelopeAttack_ ? 15 : 0;
            envelopeHolding_ = true;
            return;
        }
        envelopeStep_ = 0;
    }
    envelopeLevel_ = envelopeAttack_ ? envelopeStep_ : 15 - envelopeStep_;
}

int Psg::mix() const {
    int level = 0;
    for (unsigned channel = 0; channel < toneHigh_.size(); ++channel) {
        const bool tone = toneHigh_[channel] || (registers_[7] & (1u << channel));
        const bool noise = (noiseRegister_ & 1) || (registers_[7] & (8u << channel));
        const auto volume = registers_[8 + channel];
        if (tone && noise) level += gain[volume & 16 ? envelopeLevel_ : volume & 15];
    }
    return level;
}

}  // namespace x1
