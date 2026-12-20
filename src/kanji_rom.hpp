#pragma once

#include "z80.hpp"

#include <span>
#include <vector>

namespace x1 {

class KanjiRom {
public:
    static constexpr unsigned chipSize = 32 * 1024;
    static constexpr unsigned chipCount = 4;
    static constexpr unsigned size = chipSize * chipCount;
    static constexpr unsigned level2PackedSize = 306176;

    // The chips are supplied in filename order, kanji1.rom through kanji4.rom.
    explicit KanjiRom(std::span<const Byte> chips, std::span<const Byte> level2 = {});
    bool present() const { return !chips_.empty(); }
    bool hasLevel2() const { return !level2_.empty(); }
    Byte readTurbo(unsigned glyph, unsigned raster, bool right) const;
    Byte readX1(Word address, bool right) const;

private:
    const std::vector<Byte> chips_;
    std::vector<Byte> level2_;
};

}  // namespace x1
