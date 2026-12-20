#pragma once

#include "kanji_rom.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace x1 {

using FontRom = std::array<Byte, 2048>;
using Font16Rom = std::array<Byte, 4096>;

struct Frame {
    int width{};
    int height{};
    std::vector<std::uint32_t> pixels;
};

class Video {
public:
    Video(const FontRom& font, unsigned cpuClock, bool turbo = false, const Font16Rom* font16 = nullptr,
        const KanjiRom* kanji = nullptr);

    std::optional<Byte> input(Word port, std::uint64_t cycles);
    bool output(Word port, Byte value, std::uint64_t cycles);
    unsigned pcgWaitCycles(Word port, std::uint64_t cycles, bool reading) const;
    void setPpiC(Byte value);
    Byte ppiC() const { return ppiC_; }
    Byte videoPins(std::uint64_t cycles) const;
    Frame render(std::uint64_t cycles) const;
    std::string screenText() const;

private:
    friend class StateCodec;

    struct Beam {
        int column, line, frameLines;
        std::uint64_t frame;
    };

    const FontRom font_;
    const unsigned cpuClock_;
    const bool turbo_;
    const KanjiRom* const kanji_;
    std::optional<Font16Rom> font16_;
    std::array<Byte, 0x800> text_{}, attributes_{}, kanjiAttributes_{};
    std::array<std::array<Byte, 0x800>, 3> pcg_{};
    using GraphicsPage = std::array<std::array<Byte, 0x4000>, 3>;
    std::array<GraphicsPage, 2> graphics_{};
    std::array<Byte, 18> crtc_{};
    std::array<Byte, 3> palette_{0xaa, 0xcc, 0xf0};
    Byte priority_{}, crtcRegister_{}, ppiC_{}, screenControl_{};
    bool simultaneousWrite_{};

    Beam beam(std::uint64_t cycles) const;
    int characterWidth() const { return (ppiC_ & 0x40) ? 16 : 8; }
    bool highResolution() const { return (screenControl_ & 0x01) != 0; }
    int clocksPerCharacter() const { return (highResolution() ? 2 : 3) * characterWidth(); }
    int columns() const { return crtc_[1]; }
    int rows() const { return crtc_[6] & 0x7f; }
    int scanLines() const { return (crtc_[9] & 0x1f) + 1; }
    unsigned cellAddress(int x, int y) const;
    unsigned pcgAddress(Word port, std::uint64_t cycles) const;
    unsigned fastGlyphCell(bool programmable) const;
    unsigned kanjiGlyph(unsigned cell) const;
    bool pcgPair(unsigned cell) const { return turbo_ && (kanjiAttributes_[cell] & 0x90); }
};

}  // namespace x1
