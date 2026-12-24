#include "machine.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <utility>

namespace x1 {
namespace {
constexpr auto tapePauseCycles = 5 * Machine::clockHz;
constexpr auto diskPauseCycles = 2 * Machine::clockHz;

constexpr bool includes(FastLoad mode, FastLoad device) {
    const auto bits = static_cast<unsigned>(device);
    return (static_cast<unsigned>(mode) & bits) == bits;
}
}

Machine::Machine(const IplRom& ipl, const FontRom& font) : Machine(Model::x1ck, ipl, font) {}

Machine::Machine(Model model, std::span<const Byte> ipl, const FontRom& font, const Font16Rom* font16,
    std::span<const Byte> kanjiChips, std::span<const Byte> kanjiLevel2)
    : model_(model), ipl_(ipl.begin(), ipl.end()), kanji_(kanjiChips, kanjiLevel2),
      video_(font, clockHz, model == Model::turbo30, font16, kanji_.present() ? &kanji_ : nullptr) {
    if (ipl_.size() != iplSize(model)) throw std::invalid_argument("IPL ROM size does not match the selected model");
    if (model != Model::turbo30 && kanji_.hasLevel2()) {
        throw std::invalid_argument("Level 2 kanji ROM requires model 30");
    }
}

void Machine::mountDisk(DiskImage disk, unsigned drive, DiskAccess access, bool boot) {
    floppy_.mount(drive, std::move(disk), access);
    if (drive == 0) {
        diskBootUntil_ = boot ? cycles() + 8 * clockHz : 0;
        diskIdleUntil_ = diskInputUntil_ = 0;
    }
}

void Machine::ejectDisk(unsigned drive) {
    floppy_.eject(drive);
    if (drive == 0) diskBootUntil_ = diskIdleUntil_ = 0;
}

void Machine::mountTape(std::span<const Byte> image, bool boot) {
    cassette_.mount(image, cycles());
    // Allow the IPL to start the deck after its initial device checks.
    tapeBootUntil_ = boot ? cycles() + 8 * clockHz : 0;
    tapeIdleUntil_ = 0;
}

void Machine::ejectTape() {
    cassette_.command(0, cycles());
    tapeBootUntil_ = tapeIdleUntil_ = 0;
}

void Machine::startInputAssist() {
    initialAssistArmed_ = false;
    initialAssistDeadline_ = 0;
    initialAssistResult_.reset();
    inputAssist_ = std::make_unique<InputAssist>();
    inputAssist_->keyboardInterruptEnabled = interruptVector_ != 0;
}

bool Machine::runUntil(std::uint64_t cycle, std::span<const Word> breakpoints, bool skipFirstBreakpoint) {
    while (cpu_.cycles() < cycle) {
        if (serviceInterrupt()) {
            skipFirstBreakpoint = false;
            continue;
        }
        if (!skipFirstBreakpoint && !breakpoints.empty() && !cpu_.halted()
            && std::ranges::find(breakpoints, pc()) != breakpoints.end()) return true;
        skipFirstBreakpoint = false;
        executeInstruction();
    }
    return false;
}

bool Machine::stepInstruction() {
    serviceInterrupt();
    if (cpu_.halted()) return false;
    executeInstruction();
    return true;
}

bool Machine::serviceInterrupt() {
    if (keyReleaseCycle_ && cpu_.cycles() >= keyReleaseCycle_) {
        keyReleaseCycle_ = 0;
        keyInterrupt_ = interruptVector_ != 0;
    }
    if (interruptVector_ && (keyInterrupt_ || !keyStates_.empty()) && subReply_.empty()
        && cpu_.interrupt(interruptVector_)) {
        queueKeyReply();
        return true;
    }
    return false;
}

void Machine::executeInstruction() {
    if (inputAssist_ && programStarted_ && !cpu_.halted()) {
        const auto address = pc();
        const auto opcode = read(address);
        const auto operand = read(Word(address + 1));
        Byte compared{};
        if (opcode >= 0xb8 && opcode < 0xbf) compared = cpu_.compareOperand(opcode & 7);
        else if (opcode == 0xed && (operand & 0xe7) == 0xa1) compared = read(cpu_.hl());
        inputAssist_->instruction(opcode, operand, read(Word(address + 2)), cpu_.hl(), compared);
    }
    cpu_.step();
    if (!programStarted_ && bootMediaRead_ && !iplEnabled_) {
        programStarted_ = true;
        if (initialAssistArmed_) {
            startInputAssist();
            initialAssistDeadline_ = cycles() + initialInputAssistCycles;
        }
    }
    if (initialAssistDeadline_ && (cycles() >= initialAssistDeadline_
        || inputAssist_->hasControlEvidence())) {
        initialAssistResult_ = finishInputAssist();
    }
}

bool Machine::tapeLoading(bool bootFromTape) {
    const auto now = cycles();
    if (cassette_.moving(now)) {
        tapeBootUntil_ = 0;
        // Some loaders stop the deck for several seconds between blocks.
        tapeIdleUntil_ = now + tapePauseCycles;
        return true;
    }
    return now < tapeIdleUntil_ || (bootFromTape && now < tapeBootUntil_);
}

bool Machine::diskLoading() {
    const auto now = cycles();
    // A game polling controls during a disk transfer should keep running at normal speed.
    if (now < diskInputUntil_) return false;
    if (floppy_.operationPending(now)) {
        diskBootUntil_ = 0;
        diskIdleUntil_ = now + diskPauseCycles;
        return true;
    }
    return now < diskBootUntil_ || now < diskIdleUntil_;
}

bool Machine::mediaLoading(FastLoad mode) {
    const bool disk = includes(mode, FastLoad::disk) && diskLoading();
    const bool tape = includes(mode, FastLoad::tape) && tapeLoading(includes(mode, FastLoad::tapeBoot));
    return disk || tape;
}

bool Machine::runFastLoad(FastLoad mode) {
    if (!mediaLoading(mode)) return false;
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(12);
    psg_.disableAudio();
    do {
        runUntil(cycles() + clockHz / 60);
    } while (Clock::now() < deadline && mediaLoading(mode));
    return true;
}

void Machine::noteUserInput() {
    tapeIdleUntil_ = diskBootUntil_ = diskIdleUntil_ = 0;
    diskInputUntil_ = cycles() + clockHz / 4;
}

void Machine::setJoystick(unsigned port, Byte pressed) {
    if (pressed) noteUserInput();
    psg_.setJoystick(port, pressed);
}

void Machine::setGameKeys(GameKeyMask pressed) {
    gameKeys_ = pressed;
}

void Machine::pressKey(Byte ascii) {
    tapKey({ascii});
}

void Machine::pressFunctionKey(unsigned number) {
    tapKey(functionKey(number));
}

Machine::Key Machine::functionKey(unsigned number) {
    if (number < 1 || number > 10) return {};
    // TEN is active low. F6 through F10 use the shifted function keys on the X1.
    return {Byte(0x70 + number), Byte(number <= 5 ? 0x3f : 0x3d)};
}

void Machine::tapKey(Key key) {
    if (!key.code) return;
    noteUserInput();
    keyReleaseCycle_ = 0;
    key_ = key;
    keyInterrupt_ = interruptVector_ != 0;
}

void Machine::setHeldKey(Byte ascii, bool numericKeypad) {
    Key key{ascii};
    // E6h reports a keypad digit with the same ASCII byte and the active-low TEN flag.
    if (ascii && numericKeypad) key.status &= 0x7f;
    holdKey(key);
}

void Machine::setHeldFunctionKey(unsigned number) {
    const auto key = functionKey(number);
    if (key.code) holdKey(key);
}

void Machine::holdKey(Key key) {
    if (key == requestedKey_) return;
    requestedKey_ = key;
    if (key.code) noteUserInput();
    // Retain both edges if a short press ends before the guest reads the first reply.
    keyStates_.push_back(key);
}

Byte Machine::read(Word address) { return inspectMemory(address, true); }

Byte Machine::inspectMemory(Word address, bool mapped) const {
    if (mapped && iplEnabled_ && address < 0x8000) {
        return ipl_[address & (ipl_.size() - 1)];
    }
    return ram_[address];
}

Byte Machine::fetchOpcode(Word address) {
    // On the X1Ck, selecting the IPL ROM inserts one wait state on each M1 fetch.
    if (model_ == Model::x1ck && iplEnabled_) cpu_.addWaitCycles(1);
    return read(address);
}

void Machine::write(Word address, Byte value) { ram_[address] = value; }

Byte Machine::input(Word port) {
    const auto now = cpu_.cycles();
    if (const auto value = video_.input(port, now)) {
        cpu_.addWaitCycles(video_.pcgWaitCycles(port, now, true));
        return *value;
    }
    // Default turbo DIP settings select a 2D boot disk and non-interlaced output.
    if (model_ == Model::turbo30 && port == 0x1ff0) return 0xf1;
    if (model_ == Model::x1ck && kanjiSelected_ && (port == 0x0e80 || port == 0x0e81)) {
        if (port == 0x0e80) return kanji_.readX1(kanjiAddress_, false);
        // The right-byte read clocks the word address counter.
        return kanji_.readX1(kanjiAddress_++, true);
    }
    switch (port & 0xff00) {
    case 0x0f00:
        if (port == 0x0ffb && floppy_.readingData(now)) bootMediaRead_ = true;
        return floppy_.input(port, now);
    case 0x1900:
        if (!subReply_.empty()) {
            if (inputAssist_ && programStarted_) {
                if (keyboardReply_ && subReply_.size() == 1) inputAssist_->input(InputAssist::keyboard);
                else if (!keyboardReply_ && subCommand_ == 0xe3 && subReply_.size() <= 3) {
                    inputAssist_->input(InputAssist::Source(InputAssist::gameLow + 3 - subReply_.size()));
                }
            }
            subOutputLatch_ = subReply_.front();
            subReply_.pop_front();
        }
        // The sub-CPU data port retains its last output even after the handshake clears.
        return subOutputLatch_;
    case 0x1a00:
        if ((port & 3) == 1) {
            if (cassette_.playing()) bootMediaRead_ = true;
            // The keyboard interrupt handler reads bit 4 to restore the previous memory bank.
            return Byte(video_.videoPins(now) | (subReply_.empty() ? 0x20 : 0)
                | (iplEnabled_ ? 0 : 0x10) | 0x08 | cassette_.portB(now));
        }
        if ((port & 3) == 2) return video_.ppiC();
        break;
    case 0x1b00:
        if (psg_.readingJoystick()) {
            if (inputAssist_ && programStarted_) inputAssist_->input(InputAssist::joystick);
            noteUserInput();
        }
        return psg_.read();
    default: break;
    }
    return 0xff;
}

void Machine::output(Word port, Byte value) {
    const auto now = cpu_.cycles();
    const auto wait = video_.pcgWaitCycles(port, now, false);
    if (video_.output(port, value, now)) {
        cpu_.addWaitCycles(wait);
        return;
    }
    switch (port & 0xff00) {
    case 0x0e00:
        if (model_ != Model::x1ck || !kanji_.present()) break;
        if (port == 0x0e80) kanjiAddress_ = Word((kanjiAddress_ & 0xff00) | value);
        if (port == 0x0e81) kanjiAddress_ = Word((kanjiAddress_ & 0x00ff) | (unsigned(value) << 8));
        if (port == 0x0e82) kanjiSelected_ = (value & 1) != 0;
        break;
    case 0x0f00:
        floppy_.output(port, value, now);
        if (port == 0x0ff8 && floppy_.operationPending(now)) {
            // Even a transfer that fits inside one frame can start a multi-sector load.
            diskBootUntil_ = 0;
            diskIdleUntil_ = now + diskPauseCycles;
        }
        break;
    case 0x1900: subOutput(value); break;
    case 0x1a00:
        switch (port & 3) {
        case 2: video_.setPpiC(value); break;
        case 3:
            if (value & 0x80) {
                video_.setPpiC(0);
            } else {
                const auto mask = 1u << ((value >> 1) & 7);
                const auto previous = video_.ppiC();
                video_.setPpiC(Byte(value & 1 ? previous | mask : previous & ~mask));
            }
            break;
        default: break;
        }
        break;
    case 0x1b00: psg_.write(value, now); break;
    case 0x1c00: psg_.select(value); break;
    case 0x1d00: iplEnabled_ = true; break;
    case 0x1e00: iplEnabled_ = false; break;
    default: break;
    }
}

void Machine::queueKeyReply() {
    keyboardReply_ = true;
    if (inputAssist_ && programStarted_) inputAssist_->keyboardRead = true;
    Key key = heldKey_;
    if (!keyStates_.empty()) {
        heldKey_ = keyStates_.front();
        key = heldKey_;
        keyStates_.pop_front();
        keyReleaseCycle_ = 0;
    } else if (key_.code) {
        // Character entry supplies a tap with no separate host release event.
        key = std::exchange(key_, Key{});
        keyReleaseCycle_ = cpu_.cycles() + clockHz / 60;
    }
    subReply_.push_back(key.code ? key.status : 0xff);
    subReply_.push_back(key.code);
    keyInterrupt_ = key_.code && interruptVector_;
}

void Machine::subOutput(Byte value) {
    if (subArguments_ > 0) {
        switch (subCommand_) {
        case 0xe4: interruptVector_ = value; break;
        case 0xe7: tvCommand_ = value; break;
        case 0xe9:
            cassette_.command(value, cycles());
            if (value == 0) tapeBootUntil_ = tapeIdleUntil_ = 0;
            else if (cassette_.moving(cycles())) {
                tapeBootUntil_ = 0;
                tapeIdleUntil_ = cycles() + tapePauseCycles;
            }
            break;
        case 0xec: calendar_[3 - subArguments_] = value; break;
        case 0xee: time_[3 - subArguments_] = value; break;
        default: break;  // Timer settings are not retained.
        }
        --subArguments_;
        return;
    }

    subCommand_ = value;
    subReply_.clear();
    keyboardReply_ = false;
    switch (value) {
    case 0xe3:
        if (model_ == Model::turbo30) {
            if (!iplEnabled_ || pc() >= 0x8000) noteUserInput();
            // Latch the full state for this request, even if keys change between reads.
            subReply_.push_back(Byte(gameKeys_));
            subReply_.push_back(Byte(gameKeys_ >> 8));
            subReply_.push_back(Byte(gameKeys_ >> 16));
        }
        break;
    case 0xe4:
    case 0xe7:
    case 0xe9: subArguments_ = 1; break;
    case 0xe6:
        // Once a stopped-tape program polls controls, end the loading grace period.
        tapeIdleUntil_ = 0;
        if (!iplEnabled_ || pc() >= 0x8000) noteUserInput();
        queueKeyReply();
        break;
    case 0xe8: subReply_.push_back(tvCommand_); break;
    case 0xea: subReply_.push_back(cassette_.status(cpu_.cycles())); break;
    case 0xeb: subReply_.push_back(cassette_.sensors(cpu_.cycles())); break;
    case 0xec:
    case 0xee: subArguments_ = 3; break;
    case 0xed: subReply_.insert(subReply_.end(), calendar_.begin(), calendar_.end()); break;
    case 0xef: subReply_.insert(subReply_.end(), time_.begin(), time_.end()); break;
    default:
        if (value >= 0xd0 && value <= 0xd7) subArguments_ = 6;
        if (value >= 0xd8 && value <= 0xdf) subReply_.assign(6, 0);
        break;
    }
}

}  // namespace x1
