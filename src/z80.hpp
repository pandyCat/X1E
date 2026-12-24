#pragma once

#include <cstdint>

namespace x1 {

using Byte = std::uint8_t;
using Word = std::uint16_t;

class Bus {
public:
    virtual ~Bus() = default;
    virtual Byte read(Word address) = 0;
    virtual Byte fetchOpcode(Word address) { return read(address); }
    virtual void write(Word address, Byte value) = 0;
    virtual Byte input(Word port) = 0;
    virtual void output(Word port, Byte value) = 0;
};

struct Z80Registers {
    Word af, bc, de, hl, ix, iy, sp;
    Word alternateAf, alternateBc, alternateDe, alternateHl;
    Byte i, r;
    unsigned interruptMode;
    bool iff1, iff2;
};

class Z80 {
public:
    explicit Z80(Bus& bus) : bus_(bus) {}

    void step();
    bool interrupt(Byte vector);
    void addWaitCycles(unsigned cycles) { cycles_ += cycles; }
    Word pc() const { return pc_; }
    Z80Registers registers() const;
    Word hl() const { return Word(h_ << 8 | l_); }
    bool halted() const { return halted_; }
    Byte compareOperand(unsigned code) { return reg(code, hl(), nullptr); }
    std::uint64_t cycles() const { return cycles_; }

private:
    friend class StateCodec;

    enum Flag : Byte {
        carry = 0x01, subtract = 0x02, parityOverflow = 0x04, bit3 = 0x08,
        halfCarry = 0x10, bit5 = 0x20, zero = 0x40, sign = 0x80,
    };

    Bus& bus_;
    Word pc_{}, sp_{0xffff}, ix_{}, iy_{};
    Byte a_{}, f_{}, b_{}, c_{}, d_{}, e_{}, h_{}, l_{}, i_{}, r_{};
    Byte alternateA_{}, alternateF_{}, alternateB_{}, alternateC_{};
    Byte alternateD_{}, alternateE_{}, alternateH_{}, alternateL_{};
    unsigned interruptMode_{}, interruptDelay_{};
    bool iff1_{}, iff2_{}, halted_{};
    std::uint64_t cycles_{};

    Byte nextByte();
    Byte nextOpcode();
    Word nextWord();
    Word readWord(Word address);
    void writeWord(Word address, Word value);
    Word pop();
    void push(Word value);

    Word pair(unsigned code, const Word* index = nullptr) const;
    void setPair(unsigned code, Word value, Word* index = nullptr);
    Byte reg(unsigned code, Word address, const Word* index = nullptr);
    void setReg(unsigned code, Word address, Byte value, Word* index = nullptr);
    Word operandAddress(const Word* index);
    bool condition(unsigned code) const;
    void relativeJump(std::int8_t offset);
    void alu(unsigned operation, Byte value);
    void addToPair(Word value, Word* index);
    void adjustDecimal();
    static Byte resultFlags(Byte value);
    static Byte logicalFlags(Byte value);
    static Byte blockIoFlags(Byte b, Byte value, unsigned sum);

    unsigned execute(Byte opcode, Word* index);
    unsigned executeBits(Byte opcode, Word address, bool indexed);
    unsigned executeExtended(Byte opcode);
};

}  // namespace x1
