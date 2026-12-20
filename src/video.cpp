#include "video.hpp"

#include <algorithm>

namespace x1 {
namespace {
constexpr int width = 640;
constexpr unsigned videoClock = 42'954'545;
constexpr std::array<std::uint32_t, 8> rgb{
    0x000000, 0x0000ff, 0xff0000, 0xff00ff, 0x00ff00, 0x00ffff, 0xffff00, 0xffffff,
};

unsigned planeColor(const std::array<Byte, 3>& planes, unsigned bit) {
    return ((planes[0] >> bit) & 1) | (((planes[1] >> bit) & 1) << 1)
        | (((planes[2] >> bit) & 1) << 2);
}
}

Video::Video(const FontRom& font, unsigned cpuClock, bool turbo, const Font16Rom* font16, const KanjiRom* kanji)
    : font_(font), cpuClock_(cpuClock), turbo_(turbo), kanji_(kanji) {
    if (font16) font16_ = *font16;
}

Video::Beam Video::beam(std::uint64_t cycles) const {
    const auto ticks = cycles * videoClock / (std::uint64_t(cpuClock_) * clocksPerCharacter());
    const int lineCharacters = int(crtc_[0]) + 1;
    const int frameLines = ((crtc_[4] & 0x7f) + 1) * scanLines() + (crtc_[5] & 0x1f);
    const auto line = ticks / lineCharacters;
    return {int(ticks % lineCharacters), int(line % frameLines), frameLines, line / frameLines};
}

Byte Video::videoPins(std::uint64_t cycles) const {
    const auto position = beam(cycles);
    const int syncStart = (crtc_[7] & 0x7f) * scanLines();
    const int syncWidth = crtc_[3] >> 4;
    const int pastSync = (position.line + position.frameLines - (syncStart % position.frameLines)) % position.frameLines;
    const bool vsync = pastSync < (syncWidth ? syncWidth : 16);
    const bool display = position.line < rows() * scanLines();
    return Byte((display ? 0x80 : 0) | (vsync ? 4 : 0));
}

unsigned Video::cellAddress(int x, int y) const {
    const auto start = (unsigned(crtc_[12]) << 8) | crtc_[13];
    return (start + unsigned(y * columns() + x)) & 0x7ff;
}

unsigned Video::fastGlyphCell(bool programmable) const {
    // In fast mode the selected attribute at the end of a VRAM block supplies the glyph code.
    for (const unsigned cell : {0x7ffu, 0x3ffu, 0x5ffu, 0x1ffu}) {
        if (bool(attributes_[cell] & 0x20) == programmable) return cell;
    }
    return 0x3ff;
}

unsigned Video::kanjiGlyph(unsigned cell) const {
    return (unsigned(kanjiAttributes_[cell] & 0x1f) << 8) | text_[cell];
}

unsigned Video::pcgAddress(Word port, std::uint64_t cycles) const {
    if (screenControl_ & 0x20) {
        const auto cell = fastGlyphCell(true);
        const auto raster = port & 15u;
        if (pcgPair(cell)) return (text_[cell] & 0xfeu) * 8 + raster;
        return text_[cell] * 8u + raster / 2;
    }
    // The CRTC supplies MA and RA even during the vertical blanking interval.
    const auto position = beam(cycles);
    const auto cell = cellAddress(position.column, position.line / scanLines());
    const auto raster = (position.line % scanLines()) & 7;
    return unsigned(text_[cell]) * 8 + raster;
}

unsigned Video::pcgWaitCycles(Word port, std::uint64_t cycles, bool reading) const {
    if (!(screenControl_ & 0x20) || port < (reading ? 0x1400 : 0x1500) || port >= 0x1800
        || (!reading && simultaneousWrite_)) return 0;
    const int total = int(crtc_[0]) + 1;
    if (columns() == 0 || columns() >= total) return 0;
    // Fast CG access waits for horizontal blanking. Round the character clocks to CPU cycles.
    const int clocks = (total + columns() - beam(cycles).column) % total;
    const auto numerator = std::uint64_t(clocks) * clocksPerCharacter() * cpuClock_;
    return unsigned((numerator + videoClock - 1) / videoClock);
}

void Video::setPpiC(Byte value) {
    if ((ppiC_ & 0x20) && !(value & 0x20)) simultaneousWrite_ = true;
    ppiC_ = value;
}

std::optional<Byte> Video::input(Word port, std::uint64_t cycles) {
    // Any IN ends the graphics simultaneous-write mode.
    simultaneousWrite_ = false;
    if (port >= 0x4000) return graphics_[(screenControl_ >> 4) & 1][(port >> 14) - 1][port & 0x3fff];
    if (port >= 0x3800 && turbo_) return kanjiAttributes_[port & 0x7ff];
    if (port >= 0x3000) return text_[port & 0x7ff];
    if (port >= 0x2000) return attributes_[port & 0x7ff];
    if (port >= 0x1400 && port < 0x1800) {
        if (port >= 0x1500) return pcg_[(port >> 8) - 0x15][pcgAddress(port, cycles)];
        if (!(screenControl_ & 0x20)) return font_[pcgAddress(port, cycles)];
        const auto cell = fastGlyphCell(false);
        if (kanjiAttributes_[cell] & 0x80) {
            return kanji_ ? kanji_->readTurbo(kanjiGlyph(cell), port & 15, kanjiAttributes_[cell] & 0x40) : Byte{0xff};
        }
        if ((screenControl_ & 0x40) && font16_) return (*font16_)[text_[cell] * 16u + (port & 15u)];
        return font_[text_[cell] * 8u + ((port >> 1) & 7u)];
    }
    if ((port & 0xff01) == 0x1801 && crtcRegister_ < crtc_.size()) return crtc_[crtcRegister_];
    return std::nullopt;
}

bool Video::output(Word port, Byte value, std::uint64_t cycles) {
    const unsigned bank = port >> 14;
    auto& graphics = graphics_[(screenControl_ >> 4) & 1];
    if (simultaneousWrite_) {
        // The active-low bank selects let one OUT write to several color planes.
        for (unsigned plane = 0; plane < graphics.size(); ++plane) {
            if (bank != plane + 1) graphics[plane][port & 0x3fff] = value;
        }
    } else if (bank != 0) {
        graphics[bank - 1][port & 0x3fff] = value;
    } else if (port >= 0x3800 && turbo_) {
        kanjiAttributes_[port & 0x7ff] = value;
    } else if (port >= 0x3000) {
        text_[port & 0x7ff] = value;
    } else if (port >= 0x2000) {
        attributes_[port & 0x7ff] = value;
    } else if (port >= 0x1000 && port < 0x1300) {
        palette_[(port >> 8) - 0x10] = value;
    } else if ((port & 0xff00) == 0x1300) {
        priority_ = value;
    } else if (port >= 0x1500 && port < 0x1800) {
        pcg_[(port >> 8) - 0x15][pcgAddress(port, cycles)] = value;
    } else if ((port & 0xff00) == 0x1800) {
        if ((port & 1) == 0) crtcRegister_ = value & 31;
        else if (crtcRegister_ < crtc_.size()) crtc_[crtcRegister_] = value;
    } else if (turbo_ && (port & 0xfff0) == 0x1fd0) {
        screenControl_ = value;
    } else {
        return false;
    }
    return true;
}

std::string Video::screenText() const {
    std::string screen;
    for (int y = 0; y < std::min(rows(), 32); ++y) {
        std::string line;
        for (int x = 0; x < std::min(columns(), 80); ++x) {
            const auto code = text_[cellAddress(x, y)];
            line += code >= 32 && code < 127 ? char(code) : ' ';
        }
        const auto last = line.find_last_not_of(' ');
        if (last != std::string::npos) screen.append(line, 0, last + 1);
        screen += '\n';
    }
    return screen;
}

Frame Video::render(std::uint64_t cycles) const {
    const bool hires = highResolution();
    const int height = hires ? 400 : 200;
    Frame frame{width, height, std::vector<std::uint32_t>(width * height)};
    const int scale = characterWidth() / 8;
    const int visibleColumns = std::min(columns(), width / characterWidth());
    const int visibleLines = std::min(rows() * scanLines(), height);
    const bool blink = (beam(cycles).frame & 0x10) != 0;
    const bool interleaved = hires && !(screenControl_ & 0x02);
    const bool tallCells = (screenControl_ & 0x04) != 0;

    for (int line = 0; line < visibleLines; ++line) {
        const int row = line / scanLines();
        const int raster = line % scanLines();
        const int bitmapRaster = hires ? raster / 2 : raster;
        const auto& graphics = graphics_[interleaved ? (raster & 1) : ((screenControl_ >> 3) & 1)];
        const auto bitmapRow = tallCells ? (bitmapRaster & 15) * 0x400 : (bitmapRaster & 7) * 0x800;
        auto* pixels = frame.pixels.data() + line * width;
        std::array<bool, width> bitmapInFront{};
        for (int column = 0; column < visibleColumns; ++column) {
            const auto bitmapAddress = bitmapRow | cellAddress(column, row);
            const std::array planes{graphics[0][bitmapAddress], graphics[1][bitmapAddress],
                graphics[2][bitmapAddress]};
            for (int dot = 0; dot < 8; ++dot) {
                const auto bitmapColor = planeColor(planes, 7 - dot);
                const auto color = rgb[planeColor(palette_, bitmapColor)];
                const bool front = (priority_ & (1u << bitmapColor)) != 0;
                const int x = column * characterWidth() + dot * scale;
                std::fill_n(pixels + x, scale, color);
                std::fill_n(bitmapInFront.data() + x, scale, front);
            }
        }

        const auto rowAttribute = attributes_[cellAddress(0, row)];
        for (int column = 0; column < visibleColumns; ++column) {
            const auto cell = cellAddress(column, row);
            const auto attribute = attributes_[cell];
            const auto code = text_[cell];
            const int widthScale = attribute & 0x80 ? 2 : 1;
            const auto kanjiAttribute = kanjiAttributes_[cell];
            const bool useKanji = turbo_ && kanji_ && (kanjiAttribute & 0x80);
            const bool usePcg = !useKanji && (attribute & 0x20);
            const bool pairedPcg = usePcg && pcgPair(cell);
            const bool tallAnk = !usePcg && (hires || tallCells);
            const int glyphHeight = (useKanji || tallAnk || pairedPcg) ? 16 : 8;
            int glyphRow = raster;
            if (hires && (glyphHeight == 8 || tallCells)) glyphRow /= 2;
            if ((useKanji || pairedPcg) && !hires && !tallCells) glyphRow *= 2;
            if (!useKanji && (attribute & rowAttribute & 0x40)) {
                const auto previous = row > 0 ? cellAddress(column, row - 1) : cell;
                const bool lowerHalf = row > 0 && text_[previous] == code && attributes_[previous] == attribute;
                glyphRow = glyphRow / 2 + (lowerHalf ? glyphHeight / 2 : 0);
            }
            std::array<Byte, 3> pattern{};
            if (glyphRow < glyphHeight) {
                if (useKanji) {
                    if (!(kanjiAttribute & 0x10) || kanji_->hasLevel2()) {
                        pattern.fill(kanji_->readTurbo(kanjiGlyph(cell), glyphRow, kanjiAttribute & 0x40));
                    }
                    if ((screenControl_ & 0x80) && (kanjiAttribute & 0x20) && raster == scanLines() - 1) {
                        pattern.fill(0xff);
                    }
                } else if (usePcg) {
                    const auto address = (pairedPcg ? (code & 0xfeu) : code) * 8 + glyphRow;
                    pattern = {pcg_[0][address], pcg_[1][address], pcg_[2][address]};
                } else if (tallAnk && font16_) {
                    pattern.fill((*font16_)[unsigned(code) * 16 + glyphRow]);
                } else {
                    // Double the 8-dot rows if the optional 16-dot ROM was omitted.
                    pattern.fill(font_[unsigned(code) * 8 + (tallAnk ? glyphRow / 2 : glyphRow)]);
                }
            }
            const unsigned colorMask = attribute & 7;
            const unsigned blinkMask = (attribute & 0x10) && blink ? 7 : 0;
            const unsigned reverseMask = attribute & 0x08 ? 7 : 0;
            const int start = column * characterWidth();
            const int dotWidth = widthScale * scale;
            for (int dot = 0; dot < 8; ++dot) {
                const auto color = (planeColor(pattern, 7 - dot) & colorMask) ^ blinkMask;
                if (color == 0 && reverseMask == 0) continue;
                const int x = start + dot * dotWidth;
                for (int i = x; i < std::min(x + dotWidth, visibleColumns * characterWidth()); ++i) {
                    if (!bitmapInFront[i]) pixels[i] = rgb[color ^ reverseMask];
                }
            }
            column += widthScale - 1;
        }
    }
    return frame;
}

}  // namespace x1
