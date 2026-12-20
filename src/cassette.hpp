#pragma once

#include "z80.hpp"

#include <span>
#include <vector>

namespace x1 {

class Cassette {
public:
    explicit Cassette(unsigned clockHz) : clockHz_(clockHz) {}

    void mount(std::span<const Byte> image, std::uint64_t now);
    bool mounted() const { return !samples_.empty(); }
    bool playing() const { return transport_ == Transport::play; }
    void command(Byte value, std::uint64_t now);
    Byte status(std::uint64_t now);
    Byte sensors(std::uint64_t now);
    Byte portB(std::uint64_t now);
    bool moving(std::uint64_t now);

private:
    friend class StateCodec;

    enum class Transport : Byte {
        stopped = 1, play = 2, fastForward = 3, rewind = 4, searchForward = 5, searchReverse = 6
    };

    unsigned clockHz_;
    std::vector<Byte> samples_;
    unsigned sampleRate_{};
    // A sample occupies clockHz_ position units, preserving fractions across stops.
    std::uint64_t position_{}, end_{}, lastCycle_{}, searchEnd_{};
    Transport transport_{Transport::stopped};
    bool endOfTapeBreak_{};

    void advance(std::uint64_t now);
    bool searching() const;
    bool sampleHigh(std::uint64_t sample) const;
    std::uint64_t programGap(bool reverse) const;
};

}  // namespace x1
