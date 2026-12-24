#include "z80.hpp"

#include <bit>
#include <stdexcept>
#include <utility>

namespace x1 {
namespace {
constexpr Word word(Byte high, Byte low) { return Word((unsigned(high) << 8) | low); }
constexpr Byte high(Word value) { return Byte(value >> 8); }
constexpr Byte low(Word value) { return Byte(value); }
}

Z80Registers Z80::registers() const {
    return {word(a_, f_), word(b_, c_), word(d_, e_), hl(), ix_, iy_, sp_,
        word(alternateA_, alternateF_), word(alternateB_, alternateC_),
        word(alternateD_, alternateE_), word(alternateH_, alternateL_),
        i_, r_, interruptMode_, iff1_, iff2_};
}

Byte Z80::nextByte() { return bus_.read(pc_++); }

Byte Z80::nextOpcode() {
    r_ = Byte((r_ & 0x80) | ((r_ + 1) & 0x7f));
    return bus_.fetchOpcode(pc_++);
}

Word Z80::nextWord() {
    const auto lo = nextByte();
    return word(nextByte(), lo);
}

Word Z80::readWord(Word address) {
    const auto lo = bus_.read(address);
    return word(bus_.read(Word(address + 1)), lo);
}

void Z80::writeWord(Word address, Word value) {
    bus_.write(address, low(value));
    bus_.write(Word(address + 1), high(value));
}

Word Z80::pop() {
    const auto lo = bus_.read(sp_++);
    return word(bus_.read(sp_++), lo);
}

void Z80::push(Word value) {
    bus_.write(--sp_, high(value));
    bus_.write(--sp_, low(value));
}

Word Z80::pair(unsigned code, const Word* index) const {
    switch (code) {
    case 0: return word(b_, c_);
    case 1: return word(d_, e_);
    case 2: return index ? *index : word(h_, l_);
    default: return sp_;
    }
}

void Z80::setPair(unsigned code, Word value, Word* index) {
    switch (code) {
    case 0: b_ = high(value); c_ = low(value); break;
    case 1: d_ = high(value); e_ = low(value); break;
    case 2:
        if (index) {
            *index = value;
        } else {
            h_ = high(value);
            l_ = low(value);
        }
        break;
    default: sp_ = value;
    }
}

Byte Z80::reg(unsigned code, Word address, const Word* index) {
    switch (code) {
    case 0: return b_;
    case 1: return c_;
    case 2: return d_;
    case 3: return e_;
    case 4: return index ? high(*index) : h_;
    case 5: return index ? low(*index) : l_;
    case 6: return bus_.read(address);
    default: return a_;
    }
}

void Z80::setReg(unsigned code, Word address, Byte value, Word* index) {
    switch (code) {
    case 0: b_ = value; break;
    case 1: c_ = value; break;
    case 2: d_ = value; break;
    case 3: e_ = value; break;
    case 4: if (index) *index = word(value, low(*index)); else h_ = value; break;
    case 5: if (index) *index = word(high(*index), value); else l_ = value; break;
    case 6: bus_.write(address, value); break;
    default: a_ = value;
    }
}

Word Z80::operandAddress(const Word* index) {
    return index ? Word(*index + std::int8_t(nextByte())) : pair(2);
}

bool Z80::condition(unsigned code) const {
    constexpr Byte masks[]{zero, carry, parityOverflow, sign};
    return bool(f_ & masks[code >> 1]) == bool(code & 1);
}

void Z80::relativeJump(std::int8_t offset) { pc_ = Word(pc_ + offset); }

Byte Z80::resultFlags(Byte value) {
    return Byte((value & (sign | bit5 | bit3)) | (value == 0 ? zero : 0));
}

Byte Z80::logicalFlags(Byte value) {
    return Byte(resultFlags(value) | (std::popcount(value) % 2 == 0 ? parityOverflow : 0));
}

void Z80::alu(unsigned operation, Byte value) {
    if (operation >= 4 && operation <= 6) {
        if (operation == 4) a_ &= value;
        if (operation == 5) a_ ^= value;
        if (operation == 6) a_ |= value;
        f_ = Byte(logicalFlags(a_) | (operation == 4 ? halfCarry : 0));
        return;
    }

    const bool difference = operation >= 2;
    const int carryIn = (operation == 1 || operation == 3) && (f_ & carry) ? 1 : 0;
    const int result = difference ? int(a_) - value - carryIn : int(a_) + value + carryIn;
    const auto byte = Byte(result);
    const auto changed = a_ ^ byte;
    const auto overflow = difference ? (a_ ^ value) & changed : ~(a_ ^ value) & changed;
    f_ = Byte(resultFlags(byte) | (result < 0 || result > 255 ? carry : 0)
        | ((changed ^ value) & 0x10 ? halfCarry : 0)
        | (overflow & 0x80 ? parityOverflow : 0) | (difference ? subtract : 0));
    if (operation == 7) {
        f_ = Byte((f_ & ~(bit3 | bit5)) | (value & (bit3 | bit5)));
    } else {
        a_ = byte;
    }
}

void Z80::addToPair(Word value, Word* index) {
    const auto before = pair(2, index);
    const auto result = unsigned(before) + value;
    f_ = Byte((f_ & (sign | zero | parityOverflow)) | (high(Word(result)) & (bit3 | bit5))
        | ((before ^ value ^ result) & 0x1000 ? halfCarry : 0)
        | (result > 0xffff ? carry : 0));
    setPair(2, Word(result), index);
}

void Z80::adjustDecimal() {
    const auto before = a_;
    const bool negative = (f_ & subtract) != 0;
    const bool decimalCarry = (f_ & carry) != 0 || a_ > 0x99;
    const auto adjustment = (decimalCarry ? 0x60 : 0)
        | ((f_ & halfCarry) != 0 || (a_ & 0x0f) > 9 ? 0x06 : 0);
    a_ = Byte(negative ? a_ - adjustment : a_ + adjustment);
    f_ = Byte(logicalFlags(a_) | (f_ & subtract) | (decimalCarry ? carry : 0)
        | ((before ^ a_) & 0x10 ? halfCarry : 0));
}

bool Z80::interrupt(Byte vector) {
    if (!iff1_ || interruptDelay_ != 0) return false;
    halted_ = false;
    iff1_ = iff2_ = false;
    r_ = Byte((r_ & 0x80) | ((r_ + 1) & 0x7f));
    if (interruptMode_ == 0 && (vector & 0xc7) != 0xc7) {
        throw std::runtime_error("Mode 0 currently supports RST interrupt opcodes");
    }
    push(pc_);
    pc_ = interruptMode_ == 2 ? readWord(word(i_, vector))
        : Word(interruptMode_ == 1 ? 0x38 : vector & 0x38);
    cycles_ += interruptMode_ == 2 ? 19 : 13;
    return true;
}

void Z80::step() {
    if (interruptDelay_) --interruptDelay_;
    if (halted_) {
        r_ = Byte((r_ & 0x80) | ((r_ + 1) & 0x7f));
        bus_.fetchOpcode(Word(pc_ - 1));
        cycles_ += 4;
        return;
    }

    Word* index = nullptr;
    auto opcode = nextOpcode();
    unsigned prefixes = 0;
    while (opcode == 0xdd || opcode == 0xfd) {
        if (++prefixes > 0x10000) throw std::runtime_error("Unterminated Z80 prefix stream");
        index = opcode == 0xdd ? &ix_ : &iy_;
        cycles_ += 4;
        opcode = nextOpcode();
    }
    if (opcode == 0xcb) {
        const Word address = operandAddress(index);
        const Byte extended = index ? nextByte() : nextOpcode();
        cycles_ += executeBits(extended, address, index != nullptr);
    } else if (opcode == 0xed) {
        cycles_ += executeExtended(nextOpcode());
    } else {
        cycles_ += execute(opcode, index);
    }
}

unsigned Z80::execute(Byte opcode, Word* index) {
    const unsigned group = opcode >> 6;
    const unsigned y = (opcode >> 3) & 7;
    const unsigned z = opcode & 7;
    const unsigned p = y >> 1;
    const bool q = (y & 1) != 0;

    if (group == 1) {
        if (opcode == 0x76) {
            halted_ = true;
            return 4;
        }
        const bool memory = y == 6 || z == 6;
        const Word address = memory ? operandAddress(index) : 0;
        Word* registerPrefix = memory ? nullptr : index;
        setReg(y, address, reg(z, address, registerPrefix), registerPrefix);
        return memory ? (index ? 15 : 7) : 4;
    }
    if (group == 2) {
        const Word address = z == 6 ? operandAddress(index) : 0;
        alu(y, reg(z, address, index));
        return z == 6 ? (index ? 15 : 7) : 4;
    }

    if (group == 0) {
        switch (z) {
        case 0: {
            if (y == 0) return 4;
            if (y == 1) {
                std::swap(a_, alternateA_);
                std::swap(f_, alternateF_);
                return 4;
            }
            const auto offset = std::int8_t(nextByte());
            if (y == 2) {
                if (--b_ == 0) return 8;
                relativeJump(offset);
                return 13;
            }
            if (y >= 4 && !condition(y - 4)) return 7;
            relativeJump(offset);
            return 12;
        }
        case 1:
            if (q) {
                addToPair(pair(p, index), index);
                return 11;
            }
            setPair(p, nextWord(), index);
            return 10;
        case 2: {
            const Word address = p < 2 ? pair(p) : nextWord();
            if (p == 2) {
                if (q) setPair(2, readWord(address), index);
                else writeWord(address, pair(2, index));
                return 16;
            }
            if (q) a_ = bus_.read(address);
            else bus_.write(address, a_);
            return p < 2 ? 7 : 13;
        }
        case 3:
            setPair(p, Word(pair(p, index) + (q ? -1 : 1)), index);
            return 6;
        case 4:
        case 5: {
            const Word address = y == 6 ? operandAddress(index) : 0;
            const auto before = reg(y, address, index);
            const auto after = Byte(before + (z == 4 ? 1 : -1));
            f_ = Byte((f_ & carry) | resultFlags(after) | (z == 5 ? subtract : 0)
                | ((before ^ after) & 0x10 ? halfCarry : 0)
                | (before == (z == 4 ? 0x7f : 0x80) ? parityOverflow : 0));
            setReg(y, address, after, index);
            return y == 6 ? (index ? 19 : 11) : 4;
        }
        case 6: {
            const Word address = y == 6 ? operandAddress(index) : 0;
            setReg(y, address, nextByte(), index);
            return y == 6 ? (index ? 15 : 10) : 7;
        }
        default:
            if (y < 4) {
                const auto before = a_;
                const auto carryOut = y % 2 == 0 ? before >> 7 : before & 1;
                const auto carryIn = y < 2 ? carryOut : f_ & carry;
                a_ = Byte(y % 2 == 0 ? (before << 1) | carryIn : (before >> 1) | (carryIn << 7));
                f_ = Byte((f_ & (sign | zero | parityOverflow)) | (a_ & (bit3 | bit5)) | carryOut);
            } else if (y == 4) {
                adjustDecimal();
            } else if (y == 5) {
                a_ = Byte(~a_);
                f_ = Byte((f_ & ~(bit3 | bit5)) | (a_ & (bit3 | bit5)) | halfCarry | subtract);
            } else {
                const auto carryFlags = y == 6 || !(f_ & carry) ? carry : halfCarry;
                f_ = Byte((f_ & (sign | zero | parityOverflow)) | (a_ & (bit3 | bit5)) | carryFlags);
            }
            return 4;
        }
    }

    switch (z) {
    case 0:
        if (!condition(y)) return 5;
        pc_ = pop();
        return 11;
    case 1:
        if (!q) {
            const auto value = pop();
            if (p == 3) {
                a_ = high(value);
                f_ = low(value);
            } else {
                setPair(p, value, index);
            }
            return 10;
        }
        switch (p) {
        case 0: pc_ = pop(); return 10;
        case 1:
            std::swap(b_, alternateB_); std::swap(c_, alternateC_);
            std::swap(d_, alternateD_); std::swap(e_, alternateE_);
            std::swap(h_, alternateH_); std::swap(l_, alternateL_);
            return 4;
        case 2: pc_ = pair(2, index); return 4;
        default: sp_ = pair(2, index); return 6;
        }
    case 2: {
        const auto address = nextWord();
        if (condition(y)) pc_ = address;
        return 10;
    }
    case 3:
        switch (y) {
        case 0: pc_ = nextWord(); return 10;
        case 2: bus_.output(word(a_, nextByte()), a_); return 11;
        case 3: a_ = bus_.input(word(a_, nextByte())); return 11;
        case 4: {
            const auto value = readWord(sp_);
            writeWord(sp_, pair(2, index));
            setPair(2, value, index);
            return 19;
        }
        case 5: std::swap(d_, h_); std::swap(e_, l_); return 4;
        case 6: iff1_ = iff2_ = false; return 4;
        case 7: iff1_ = iff2_ = true; interruptDelay_ = 1; return 4;
        default: break;  // Prefixes are dispatched before this decoder.
        }
        break;
    case 4: {
        const auto address = nextWord();
        if (!condition(y)) return 10;
        push(pc_);
        pc_ = address;
        return 17;
    }
    case 5:
        if (!q) {
            push(p == 3 ? word(a_, f_) : pair(p, index));
            return 11;
        }
        if (p == 0) {
            const auto address = nextWord();
            push(pc_);
            pc_ = address;
            return 17;
        }
        break;
    case 6: alu(y, nextByte()); return 7;
    case 7: push(pc_); pc_ = Word(y * 8); return 11;
    }
    throw std::logic_error("Unexpected Z80 opcode in base decoder");
}

unsigned Z80::executeBits(Byte opcode, Word address, bool indexed) {
    const unsigned group = opcode >> 6;
    const unsigned y = (opcode >> 3) & 7;
    const unsigned z = opcode & 7;
    const unsigned source = indexed ? 6 : z;
    const auto value = reg(source, address);

    if (group == 1) {
        const auto mask = 1u << y;
        const auto xy = indexed ? high(address) : value;
        f_ = Byte((f_ & carry) | halfCarry | (xy & (bit3 | bit5))
            | (value & mask ? value & mask & sign : zero | parityOverflow));
        return indexed ? 16 : (z == 6 ? 12 : 8);
    }

    Byte result{};
    if (group >= 2) {
        const auto mask = 1u << y;
        result = Byte(group == 2 ? value & ~mask : value | mask);
    } else {
        bool carryOut{};
        if (y % 2 == 0) {
            carryOut = (value & 0x80) != 0;
            const bool shiftedIn = y == 0 ? carryOut : (y == 2 ? (f_ & carry) != 0 : y == 6);
            result = Byte((value << 1) | unsigned(shiftedIn));
        } else {
            carryOut = (value & 1) != 0;
            const bool shiftedIn = y == 1 ? carryOut : (y == 3 ? (f_ & carry) != 0
                : (y == 5 && (value & 0x80) != 0));
            result = Byte((value >> 1) | (shiftedIn ? 0x80 : 0));
        }
        f_ = Byte(logicalFlags(result) | (carryOut ? carry : 0));
    }
    setReg(source, address, result);
    if (indexed && z != 6) setReg(z, 0, result);
    return indexed ? 19 : (z == 6 ? 15 : 8);
}

Byte Z80::blockIoFlags(Byte b, Byte value, unsigned sum) {
    return Byte(resultFlags(b) | (value & 0x80 ? subtract : 0)
        | (sum > 255 ? carry | halfCarry : 0)
        | (logicalFlags(Byte((sum & 7) ^ b)) & parityOverflow));
}

unsigned Z80::executeExtended(Byte opcode) {
    const unsigned y = (opcode >> 3) & 7;
    const unsigned z = opcode & 7;
    if ((opcode & 0xc0) == 0x40) {
        switch (z) {
        case 0: {
            const auto value = bus_.input(pair(0));
            if (y != 6) setReg(y, 0, value);
            f_ = Byte((f_ & carry) | logicalFlags(value));
            return 12;
        }
        case 1: bus_.output(pair(0), y != 6 ? reg(y, 0) : 0); return 12;
        case 2: {
            const auto before = pair(2);
            const auto operand = pair(y >> 1);
            const bool difference = (y & 1) == 0;
            const int carryIn = f_ & carry;
            const int result = difference ? int(before) - operand - carryIn : int(before) + operand + carryIn;
            const auto value = Word(result);
            const auto changed = before ^ value;
            const auto overflow = difference ? (before ^ operand) & changed : ~(before ^ operand) & changed;
            f_ = Byte((high(value) & (sign | bit3 | bit5)) | (value == 0 ? zero : 0)
                | ((changed ^ operand) & 0x1000 ? halfCarry : 0)
                | (overflow & 0x8000 ? parityOverflow : 0)
                | (difference ? subtract : 0) | (result < 0 || result > 0xffff ? carry : 0));
            setPair(2, value);
            return 15;
        }
        case 3: {
            const auto address = nextWord();
            if (y & 1) setPair(y >> 1, readWord(address));
            else writeWord(address, pair(y >> 1));
            return 20;
        }
        case 4: { const auto value = a_; a_ = 0; alu(2, value); return 8; }
        case 5: pc_ = pop(); iff1_ = iff2_; return 14;
        case 6: {
            constexpr unsigned modes[]{0, 0, 1, 2, 0, 0, 1, 2};
            interruptMode_ = modes[y];
            return 8;
        }
        case 7:
            if (y == 0) { i_ = a_; return 9; }
            if (y == 1) { r_ = a_; return 9; }
            if (y == 2 || y == 3) {
                a_ = y == 2 ? i_ : r_;
                f_ = Byte((f_ & carry) | resultFlags(a_) | (iff2_ ? parityOverflow : 0));
                return 9;
            }
            if (y == 4 || y == 5) {
                const auto address = pair(2);
                const auto value = bus_.read(address);
                const auto nibble = a_ & 0x0f;
                bus_.write(address, Byte(y == 4 ? (nibble << 4) | (value >> 4) : (value << 4) | nibble));
                a_ = Byte((a_ & 0xf0) | (y == 4 ? value & 0x0f : value >> 4));
                f_ = Byte((f_ & carry) | logicalFlags(a_));
                return 18;
            }
            break;
        }
    }

    if ((opcode & 0xe4) == 0xa0) {
        const int direction = (y & 1) ? -1 : 1;
        const auto address = pair(2);
        const auto nextAddress = Word(address + direction);
        bool active{};
        if (z <= 1) {
            const auto value = bus_.read(address);
            const auto count = Word(pair(0) - 1);
            setPair(0, count);
            active = count != 0;
            if (z == 0) {
                bus_.write(pair(1), value);
                setPair(1, Word(pair(1) + direction));
                const auto sum = Byte(a_ + value);
                f_ = Byte((f_ & (sign | zero | carry)) | (sum & bit3) | ((sum & 2) << 4)
                    | (active ? parityOverflow : 0));
            } else {
                const auto difference = Byte(a_ - value);
                const bool half = ((a_ ^ value ^ difference) & 0x10) != 0;
                const auto adjusted = Byte(difference - half);
                f_ = Byte((f_ & carry) | (resultFlags(difference) & (sign | zero))
                    | (active ? parityOverflow : 0) | (half ? halfCarry : 0)
                    | subtract | (adjusted & bit3) | ((adjusted & 2) << 4));
                active = active && difference != 0;
            }
        } else if (z == 2) {
            const auto value = bus_.input(pair(0));
            bus_.write(address, value);
            --b_;
            active = b_ != 0;
            f_ = blockIoFlags(b_, value, unsigned(value) + Byte(c_ + direction));
        } else {
            const auto value = bus_.read(address);
            --b_;
            active = b_ != 0;
            bus_.output(pair(0), value);
            f_ = blockIoFlags(b_, value, unsigned(value) + low(nextAddress));
        }
        setPair(2, nextAddress);
        if ((y & 2) != 0 && active) {
            pc_ = Word(pc_ - 2);
            return 21;
        }
        return 16;
    }

    // Undefined ED opcodes are two-byte NOPs.
    return 8;
}

}  // namespace x1
