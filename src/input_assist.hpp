#pragma once

#include "z80.hpp"

#include <array>
#include <bitset>

namespace x1 {

// Advisory observations of guest input. This data is never part of a save state.
struct InputAssist {
    enum Source : Byte { none, keyboard, gameLow, gameMiddle, gameHigh, joystick };

    bool keyboardRead{}, keyboardInterruptEnabled{}, joystickRead{}, joystickUsed{};
    std::bitset<256> keyCodes;
    std::uint32_t gameKeys{};

    bool hasControlEvidence() const { return joystickUsed || gameKeys != 0 || keyCodes.any(); }

    void instruction(Byte opcode, Byte operand, Byte next, Word hl, Byte compared = 0);
    void input(Source source);

private:
    std::array<Source, 8> registers_{};
    std::array<Source, 65536> memory_{};
    Byte inputRegister_{6};
    void test(Source source, Byte mask);
    void compare(Source source, Byte value);
};

}  // namespace x1
