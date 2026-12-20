#include "kanji_rom.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace x1 {
namespace {

constexpr unsigned x1Symbols = 0x0100;
constexpr unsigned x1Ideographs = 0x4000;
constexpr unsigned x1JisRowSize = 0x0600;
constexpr unsigned level2Base = 0x1000;
constexpr unsigned bytesPerGlyph = 32;

unsigned turboGlyph(unsigned jisRow, unsigned jisColumn) {
    // X1 Technical Reference, fig. 3-2. Symbols and JIS rows 70h to 77h pack
    // three column blocks into 768 glyphs. Rows 30h to 6Fh are interleaved.
    constexpr std::array packedBlocks{0u, 0u, 2u, 1u};
    const auto columnBlock = jisColumn >> 5;
    unsigned high;
    if (jisRow < 0x28) high = packedBlocks[columnBlock];
    else if (jisRow >= 0x70) high = 0x1c + packedBlocks[columnBlock];
    else high = 2 * (3 * ((jisRow >> 4) - 3) + 1 + columnBlock) + ((jisRow >> 3) & 1);
    return (high << 8) | ((jisRow & 7) << 5) | (jisColumn & 31);
}

unsigned shiftJis(unsigned jisRow, unsigned jisColumn) {
    const auto lead = ((jisRow + 1) >> 1) + (jisRow < 0x5f ? 0x70 : 0xb0);
    const auto trail = (jisRow & 1) ? jisColumn + (jisColumn < 0x60 ? 0x1f : 0x20) : jisColumn + 0x7e;
    return (lead << 8) | trail;
}

}

KanjiRom::KanjiRom(std::span<const Byte> chips, std::span<const Byte> level2) : chips_(chips.begin(), chips.end()) {
    if (present() && chips_.size() != size) throw std::invalid_argument("Expected four 32 KiB kanji ROMs");
    if (level2.empty()) return;
    if (!present()) throw std::invalid_argument("Level 2 kanji ROM requires the four level 1 ROMs");
    if (level2.size() != level2PackedSize) throw std::invalid_argument("Expected a 306176-byte level 2 kanji ROM");

    level2_.resize(level2Base * bytesPerGlyph);
    // FNT1616.X1 format packs ranges of Shift-JIS codes with left and right bytes
    // alternating. Copy only level 2 into its turbo addresses and leave gaps blank.
    for (unsigned row = 0x50; row <= 0x74; ++row) {
        for (unsigned column = 0x21; column <= 0x7e; ++column) {
            const auto code = shiftJis(row, column);
            if (code >= 0xeab0) break;
            const auto offset = code < 0xe040 ? 0x7000 + (code - 0x8890) * bytesPerGlyph
                                             : 0x35e00 + (code - 0xe040) * bytesPerGlyph;
            const auto glyph = turboGlyph(row, column) - level2Base;
            std::copy_n(level2.data() + offset, bytesPerGlyph, level2_.data() + glyph * bytesPerGlyph);
        }
    }
}

Byte KanjiRom::readTurbo(unsigned glyph, unsigned raster, bool right) const {
    if (raster >= 16 || glyph >= 2 * level2Base) return 0xff;
    if (glyph >= level2Base) {
        if (!hasLevel2()) return 0xff;
        return level2_[(glyph - level2Base) * bytesPerGlyph + raster * 2 + unsigned(right)];
    }
    if (!present()) return 0xff;
    // Left half: chips 4 and 3. Right half: chips 2 and 1.
    const auto chip = (right ? 1u : 3u) - (glyph >> 11);
    return chips_[chip * chipSize + (glyph & 0x7ff) * 16 + raster];
}

Byte KanjiRom::readX1(Word address, bool right) const {
    if (!present()) return 0xff;
    // The CZ-8KR stores the high byte of each JIS row's base at 00xx.
    if (address < x1Symbols) {
        if (right) return 0;
        if (address >= 0x21 && address <= 0x28) return Byte(1 + (address - 0x21) * 6);
        if (address >= 0x30 && address <= 0x4f) return Byte(0x40 + (address - 0x30) * 6);
        return 0xff;
    }

    // The supplied chips are in turbo layout. Translate the X1's linear JIS rows
    // to the same glyphs in the turbo ROM, leaving absent rows unpopulated.
    const bool symbols = address < x1Ideographs;
    const auto offset = unsigned(address) - (symbols ? x1Symbols : x1Ideographs);
    const auto jisRow = (symbols ? 0x21u : 0x30u) + offset / x1JisRowSize;
    if (symbols && jisRow >= 0x28) return 0xff;
    const auto jisColumn = 0x20 + (offset % x1JisRowSize) / 16;
    return readTurbo(turboGlyph(jisRow, jisColumn), offset & 15, right);
}

}  // namespace x1
