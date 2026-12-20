#include "input_assist.hpp"

namespace x1 {

void InputAssist::input(Source source) {
    if (source == keyboard) keyboardRead = true;
    if (source == joystick) joystickRead = true;
    if (inputRegister_ != 6) registers_[inputRegister_] = source;
}

void InputAssist::test(Source source, Byte mask) {
    if (source == joystick && (mask & 0x6f)) joystickUsed = true;
    if (source >= gameLow && source <= gameHigh) {
        gameKeys |= std::uint32_t(mask) << (8 * (source - gameLow));
    }
}

void InputAssist::compare(Source source, Byte value) {
    if (source == keyboard && (value == 8 || value == 9 || value == 13 || (value >= 0x1b && value < 0x7f))) {
        keyCodes.set(value);
    }
    if (source == joystick && (value == 0xff || (value & 0x6f))) test(source, 0x6f);
}

void InputAssist::instruction(Byte opcode, Byte operand, Byte next, Word hl, Byte compared) {
    constexpr unsigned accumulator = 7;
    const auto absolute = Word(operand | next << 8);
    const unsigned destination = (opcode >> 3) & 7;
    const unsigned source = opcode & 7;
    auto& a = registers_[accumulator];
    inputRegister_ = 6;

    // Follow common register and RAM transfers from the real I/O instruction to the test.
    if (opcode == 0xed && (operand & 0xc7) == 0x40) {
        inputRegister_ = (operand >> 3) & 7;
        registers_[inputRegister_] = none;
    } else if (opcode == 0xed && (operand & 0xe7) == 0xa1) {
        // CPI/CPIR and CPD/CPDR compare a key against a table in memory.
        compare(a, compared);
        registers_[0] = registers_[1] = registers_[4] = registers_[5] = none;
    } else if (opcode == 0xdb) {
        inputRegister_ = accumulator;
        a = none;
    } else if (opcode == 0xcb) {
        const unsigned reg = operand & 7;
        auto& value = reg == 6 ? memory_[hl] : registers_[reg];
        if ((operand >> 6) == 1) test(value, Byte(1u << ((operand >> 3) & 7)));
        else value = none;
    } else if (opcode >= 0x40 && opcode < 0x80 && opcode != 0x76) {
        auto& target = destination == 6 ? memory_[hl] : registers_[destination];
        target = source == 6 ? memory_[hl] : registers_[source];
    } else if (opcode == 0x32) {
        memory_[absolute] = a;
    } else if (opcode == 0x3a) {
        a = memory_[absolute];
    } else if (opcode == 0xfe || opcode == 0xee) {
        compare(a, operand);
        if (opcode == 0xee && a == keyboard) a = none;
    } else if (opcode >= 0xb8 && opcode < 0xbf) {
        compare(a, compared);
    } else if (opcode == 0xe6) {
        test(a, operand);
    } else if ((opcode & 0xf8) == 0xb0) {
        // OR A preserves A. A zero test for any key does not identify specific game keys.
        if (source != accumulator) a = none;
        else if (a == joystick) test(a, 0xff);
    } else if ((opcode & 0xc7) == 0x06 || (opcode & 0xc7) == 0x04 || (opcode & 0xc7) == 0x05) {
        (destination == 6 ? memory_[hl] : registers_[destination]) = none;
    } else if ((opcode >= 0x80 && opcode < 0xb8) || opcode == 0x0a || opcode == 0x1a
               || (opcode & 0xc7) == 0xc6 || opcode == 0xf1) {
        a = none;
    }
}

}  // namespace x1
