#pragma once

#include "cassette.hpp"
#include "floppy.hpp"
#include "input_assist.hpp"
#include "psg.hpp"
#include "video.hpp"

#include <array>
#include <deque>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace x1 {

using IplRom = std::array<Byte, 4096>;
using TurboIplRom = std::array<Byte, 32768>;
enum class Model { x1ck, turbo30 };
enum class FastLoad : unsigned { off = 0, disk = 1, tape = 2, tapeBoot = 2 | 4 };

constexpr FastLoad operator|(FastLoad lhs, FastLoad rhs) {
    return static_cast<FastLoad>(static_cast<unsigned>(lhs) | static_cast<unsigned>(rhs));
}

using GameKeyMask = std::uint32_t;

// X1 System Lab, fig. III-52. The first E3h reply byte occupies the low eight bits.
enum class GameKey : unsigned {
    q = 7, w = 6, e = 5, a = 4, d = 3, z = 2, x = 1, c = 0,
    keypad7 = 15, keypad4 = 14, keypad1 = 13, keypad8 = 12,
    keypad2 = 11, keypad9 = 10, keypad6 = 9, keypad3 = 8,
    escape = 23, keypadDivide = 22, keypadMinus = 21, keypadPlus = 20,
    keypadMultiply = 19, tab = 18, space = 17, enter = 16,
};

constexpr GameKeyMask gameKeyBit(GameKey key) {
    return GameKeyMask{1} << static_cast<unsigned>(key);
}

constexpr std::size_t iplSize(Model model) {
    return model == Model::turbo30 ? TurboIplRom{}.size() : IplRom{}.size();
}

class Machine final : private Bus {
public:
    static constexpr unsigned clockHz = 4'000'000;

    Machine(const IplRom& ipl, const FontRom& font);
    Machine(Model model, std::span<const Byte> ipl, const FontRom& font, const Font16Rom* font16 = nullptr,
        std::span<const Byte> kanjiChips = {}, std::span<const Byte> kanjiLevel2 = {});
    Machine(const Machine&) = delete;
    Machine& operator=(const Machine&) = delete;
    void mountDisk(DiskImage disk, unsigned drive = 0, DiskAccess access = DiskAccess::readOnly, bool boot = true);
    void ejectDisk(unsigned drive);
    const DiskImage* mountedDisk(unsigned drive) const { return floppy_.mountedDisk(drive); }
    void mountTape(std::span<const Byte> image, bool boot = true);
    void ejectTape();
    bool mountedTape() const { return cassette_.mounted(); }
    // Return true when execution stops before an instruction at a breakpoint.
    bool runUntil(std::uint64_t cycle, std::span<const Word> breakpoints = {}, bool skipFirstBreakpoint = false);
    bool stepInstruction();
    bool runFastLoad(FastLoad mode);
    void pressKey(Byte ascii);
    void pressFunctionKey(unsigned number);
    void setHeldKey(Byte ascii, bool numericKeypad = false);  // Zero releases the held key.
    void setHeldFunctionKey(unsigned number);
    void setGameKeys(GameKeyMask pressed);
    void setJoystick(unsigned port, Byte pressed);
    void enableAudio() { psg_.enableAudio(cpu_.cycles()); }
    std::vector<std::int16_t> takeAudio() { return psg_.takeAudio(cpu_.cycles()); }
    Frame renderFrame() const { return video_.render(cpu_.cycles()); }
    std::string screenText() const { return video_.screenText(); }
    Byte inspectMemory(Word address, bool mapped) const;
    Word pc() const { return cpu_.pc(); }
    Z80Registers registers() const { return cpu_.registers(); }
    std::uint64_t cycles() const { return cpu_.cycles(); }
    Model model() const { return model_; }
    bool programStarted() const { return programStarted_; }
    static constexpr auto initialInputAssistCycles = 15ull * clockHz;
    void armInitialInputAssist() { initialAssistArmed_ = true; }
    void startInputAssist();
    std::unique_ptr<InputAssist> finishInputAssist() {
        initialAssistDeadline_ = 0;
        return std::move(inputAssist_);
    }
    std::unique_ptr<InputAssist> takeInitialInputAssist() { return std::move(initialAssistResult_); }
    std::vector<Byte> saveState();
    std::unique_ptr<Machine> restoreState(std::span<const Byte> state) const;

private:
    friend class StateCodec;
    struct StateRestore {};
    Machine(const Machine& source, StateRestore, const FontRom& font, const Font16Rom* font16);

    struct Key {
        Byte code{};
        Byte status{0xbf};
        bool operator==(const Key&) const = default;
    };

    const Model model_;
    const std::vector<Byte> ipl_;
    Z80 cpu_{*this};
    std::array<Byte, 0x10000> ram_{};
    const KanjiRom kanji_;
    Video video_;
    Psg psg_{clockHz};
    std::deque<Byte> subReply_;
    Byte subOutputLatch_{0xff};
    std::deque<Key> keyStates_;
    std::array<Byte, 3> calendar_{0x84, 0x10, 0x01};
    std::array<Byte, 3> time_{};
    Floppy floppy_;
    Cassette cassette_{clockHz};
    std::uint64_t keyReleaseCycle_{};
    std::uint64_t tapeBootUntil_{}, tapeIdleUntil_{};
    std::uint64_t diskBootUntil_{}, diskIdleUntil_{}, diskInputUntil_{};
    Byte subCommand_{}, subArguments_{}, interruptVector_{};
    Key key_, requestedKey_, heldKey_;
    GameKeyMask gameKeys_{};
    Byte tvCommand_{};
    bool iplEnabled_{true}, keyInterrupt_{};
    bool bootMediaRead_{}, programStarted_{};
    Word kanjiAddress_{};
    bool kanjiSelected_{};
    std::unique_ptr<InputAssist> inputAssist_;
    std::unique_ptr<InputAssist> initialAssistResult_;
    std::uint64_t initialAssistDeadline_{};
    bool initialAssistArmed_{};
    bool keyboardReply_{};

    bool serviceInterrupt();
    void executeInstruction();
    Byte read(Word address) override;
    Byte fetchOpcode(Word address) override;
    void write(Word address, Byte value) override;
    Byte input(Word port) override;
    void output(Word port, Byte value) override;
    void subOutput(Byte value);
    bool mediaLoading(FastLoad mode);
    bool diskLoading();
    bool tapeLoading(bool bootFromTape);
    void noteUserInput();
    static Key functionKey(unsigned number);
    void tapKey(Key key);
    void holdKey(Key key);
    void queueKeyReply();
};

}  // namespace x1
