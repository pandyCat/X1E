#include "cassette.hpp"

#include <algorithm>
#include <iterator>
#include <stdexcept>

namespace x1 {
namespace {
constexpr std::size_t headerSize = 0x28;

std::uint32_t little32(std::span<const Byte> bytes, std::size_t offset) {
    return std::uint32_t(bytes[offset]) | (std::uint32_t(bytes[offset + 1]) << 8)
        | (std::uint32_t(bytes[offset + 2]) << 16) | (std::uint32_t(bytes[offset + 3]) << 24);
}
}

void Cassette::mount(std::span<const Byte> image, std::uint64_t now) {
    constexpr Byte signature[]{'T', 'A', 'P', 'E'};
    if (image.size() < headerSize || !std::equal(std::begin(signature), std::end(signature), image.begin())) {
        throw std::runtime_error("TAP: expected a Sharp X1 TAPE header");
    }
    if (image[0x1b] != 1) throw std::runtime_error("TAP: unsupported sampling format");

    const auto rate = little32(image, 0x1c);
    const auto count = little32(image, 0x20);
    const auto payload = image.subspan(headerSize);
    if (rate == 0 || rate > clockHz_) throw std::runtime_error("TAP: invalid sample rate");
    const auto packedBytes = (std::uint64_t(count) + 7) / 8;
    if (count == 0 || packedBytes > payload.size()) {
        throw std::runtime_error("TAP: invalid or truncated sample data");
    }

    const auto samples = payload.first(static_cast<std::size_t>(packedBytes));
    samples_.assign(samples.begin(), samples.end());
    sampleRate_ = rate;
    end_ = std::uint64_t(count) * clockHz_;
    position_ = 0;
    lastCycle_ = now;
    transport_ = Transport::stopped;
    endOfTapeBreak_ = false;
}

void Cassette::command(Byte value, std::uint64_t now) {
    advance(now);
    if (samples_.empty()) return;
    switch (value) {
    case 0:
        samples_.clear();
        position_ = end_ = 0;
        transport_ = Transport::stopped;
        endOfTapeBreak_ = false;
        break;
    case 1: transport_ = Transport::stopped; break;
    case 2:
        transport_ = position_ < end_ ? Transport::play : Transport::stopped;
        endOfTapeBreak_ = position_ == end_;
        break;
    case 3: transport_ = position_ < end_ ? Transport::fastForward : Transport::stopped; break;
    case 4: transport_ = position_ > 0 ? Transport::rewind : Transport::stopped; break;
    case 5:
    case 6: {
        const auto search = static_cast<Transport>(value);
        const bool reverse = search == Transport::searchReverse;
        if (position_ != (reverse ? 0 : end_)) {
            searchEnd_ = programGap(reverse);
            transport_ = search;
        } else {
            transport_ = Transport::stopped;
        }
        break;
    }
    default: break;  // Recording is outside playback support.
    }
}

bool Cassette::searching() const {
    return transport_ == Transport::searchForward || transport_ == Transport::searchReverse;
}

bool Cassette::sampleHigh(std::uint64_t sample) const {
    return (samples_[sample / 8] & (0x80 >> (sample % 8))) != 0;
}

std::uint64_t Cassette::programGap(bool reverse) const {
    constexpr unsigned gapSeconds = 4;
    // A reverse search just after a recording starts must reach the preceding recording.
    const auto minimumGapOffset = reverse ? std::uint64_t(sampleRate_) : 0;
    // At a sample boundary, rewind reads the sample before the head.
    const auto first = (reverse ? position_ - 1 : position_) / clockHz_;
    const auto count = reverse ? first + 1 : end_ / clockHz_ - first;
    const auto gap = std::uint64_t(sampleRate_) * gapSeconds;
    auto level = sampleHigh(first);
    std::uint64_t runStart = 0;
    // Pass the initial signal run, which may be the gap at the current stop position.
    for (std::uint64_t distance = 1; distance < count; ++distance) {
        const auto sample = reverse ? first - distance : first + distance;
        const auto nextLevel = sampleHigh(sample);
        if (nextLevel != level) {
            level = nextLevel;
            runStart = distance;
        }
        if (runStart != 0 && runStart >= minimumGapOffset && distance - runStart + 1 == gap) {
            return (reverse ? sample : sample + 1) * clockHz_;
        }
    }
    return reverse ? 0 : end_;
}

void Cassette::advance(std::uint64_t now) {
    const auto elapsed = now - lastCycle_;
    lastCycle_ = now;
    if (transport_ == Transport::stopped) return;

    const bool rewinding = transport_ == Transport::rewind || transport_ == Transport::searchReverse;
    const bool playing = transport_ == Transport::play;
    const auto speed = std::uint64_t(sampleRate_) * (playing ? 1 : 16);
    const auto target = searching() ? searchEnd_ : (rewinding ? 0 : end_);
    const auto remaining = rewinding ? position_ - target : target - position_;
    if (elapsed >= (remaining + speed - 1) / speed) {
        position_ = target;
        transport_ = Transport::stopped;
        endOfTapeBreak_ = playing;
    } else if (rewinding) {
        position_ -= elapsed * speed;
    } else {
        position_ += elapsed * speed;
    }
}

Byte Cassette::status(std::uint64_t now) {
    advance(now);
    return samples_.empty() ? 0 : static_cast<Byte>(transport_);
}

Byte Cassette::sensors(std::uint64_t now) {
    advance(now);
    if (samples_.empty()) return 0;
    // Bit 0 is the active-low end-of-tape sensor, independent of deck motion.
    return Byte(0x06 | (position_ < end_ ? 1 : 0));
}

bool Cassette::moving(std::uint64_t now) {
    advance(now);
    return transport_ != Transport::stopped;
}

Byte Cassette::portB(std::uint64_t now) {
    advance(now);
    Byte pins = endOfTapeBreak_ ? 0 : 1;  // Active-low BREAK on PB0.
    endOfTapeBreak_ = false;
    if (searching()) pins |= 0x40;  // Sub-CPU busy during APSS.
    if (transport_ == Transport::play && sampleHigh(position_ / clockHz_)) pins |= 2;
    return pins;
}

}  // namespace x1
