#include "machine.hpp"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
using namespace x1;

std::vector<Byte> bootRom(Model model, bool testKeyboard = false) {
    // Start in IPL, copy the guest to RAM, then execute an actual full sector read there.
    std::vector<Byte> rom(iplSize(model));
    std::vector<Byte> guest{
        0x01, 0, 0x1e, 0xaf, 0xed, 0x79,         // Disable the IPL overlay.
        0x01, 0xfc, 0x0f, 0x3e, 0x81, 0xed, 0x79, // Drive 1 motor.
        0x0e, 0xfa, 0x3e, 1, 0xed, 0x79,          // Sector 1.
        0x0e, 0xf8, 0x3e, 0x80, 0xed, 0x79,       // Read.
        0x16, 0,                                   // 256 bytes.
        0xed, 0x78, 0xe6, 2, 0x28, 0xfa,           // Wait for DRQ.
        0x0e, 0xfb, 0xed, 0x78, 0x0e, 0xf8,       // Consume a byte.
        0x15, 0x20, 0xf1,                          // Repeat until sector complete.
    };
    if (testKeyboard) {
        const Byte keyboard[]{
            0x01, 0, 0x19, 0x3e, 0xe6, 0xed, 0x79, // E6h keyboard request.
            0xed, 0x78, 0xed, 0x78, 0xfe, 'X', 0xfe, 'Z',
        };
        guest.insert(guest.end(), std::begin(keyboard), std::end(keyboard));
    }
    if (model == Model::x1ck) {
        const Byte write[]{
            0x0e, 0xfa, 0x3e, 2, 0xed, 0x79,      // Sector 2.
            0x0e, 0xf8, 0x3e, 0xa0, 0xed, 0x79,   // Write.
            0x16, 0,
            0xed, 0x78, 0xe6, 2, 0x28, 0xfa,
            0x0e, 0xfb, 0x3e, 0xa5, 0xed, 0x79, 0x0e, 0xf8,
            0x15, 0x20, 0xef,
            0x01, 0, 0x19, 0x3e, 0xe9, 0xed, 0x79, 0x3e, 2, 0xed, 0x79, // Play tape.
        };
        guest.insert(guest.end(), std::begin(write), std::end(write));
    }
    guest.push_back(0x76); // HALT.
    const Byte ipl[]{0xf3, 0x21, 0, 1, 0x11, 0, 0x80, 0x01, Byte(guest.size()), 0, 0xed, 0xb0, 0xc3, 0, 0x80};
    std::copy(std::begin(ipl), std::end(ipl), rom.begin());
    std::copy(guest.begin(), guest.end(), rom.begin() + 0x100);
    return rom;
}

bool checkInitialAssist(bool testKeyboard) {
    Machine machine(Model::turbo30, bootRom(Model::turbo30, testKeyboard), FontRom{});
    machine.mountDisk(DiskImage::fromRaw2D(std::vector<Byte>(327'680)), 1);
    machine.armInitialInputAssist();
    machine.runUntil(12'000);
    if (!machine.programStarted() || machine.takeInitialInputAssist()) return false;
    machine.runUntil(2'000'000);
    auto result = machine.takeInitialInputAssist();
    if (testKeyboard) {
        return result && result->keyCodes.count() == 1 && result->keyCodes.test('X')
            && !machine.takeInitialInputAssist();
    }
    if (result) return false;
    machine.runUntil(Machine::initialInputAssistCycles + 12'000);
    result = machine.takeInitialInputAssist();
    return result && !result->hasControlEvidence() && !machine.takeInitialInputAssist();
}

template<class Action> bool rejects(Action action) {
    try {
        action();
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}

bool check(Model model) {
    Machine main(model, bootRom(model), FontRom{});
    if (main.programStarted() || !rejects([&] { main.saveState(); })) return false;
    const bool writable = model == Model::x1ck;
    const std::vector<Byte> disk(327'680, 0x42);
    main.mountDisk(DiskImage::fromRaw2D(disk, writable), 1, writable ? DiskAccess::sessionWrite : DiskAccess::readOnly);
    if (writable) {
        std::array<Byte, 0x28 + 32> tape{};
        std::copy_n("TAPE", 4, tape.begin());
        tape[0x1b] = 1;
        tape[0x1c] = 8;
        tape[0x21] = 1;
        std::fill_n(tape.begin() + 0x28, 32, 0x55);
        main.mountTape(tape, false);
    }
    main.enableAudio();
    main.runUntil(12'000); // The guest is still reading the first sector.
    if (!main.programStarted()) return false;
    main.takeAudio();
    const auto snapshot = main.saveState();
    auto restored = main.restoreState(snapshot);
    if (restored->saveState() != snapshot || restored->cycles() != main.cycles()) return false;
    auto legacy = snapshot;
    legacy[4] = 1; // The version 1 format ends before the sub-CPU output latch.
    legacy.pop_back();
    if (main.restoreState(legacy)->saveState() != snapshot) return false;
    main.runUntil(2'000'000);
    restored->runUntil(2'000'000);
    if (main.takeAudio() != restored->takeAudio() || main.saveState() != restored->saveState()) return false;
    if (writable) {
        const auto changed = main.mountedDisk(1)->image();
        if (changed[256] != 0xa5 || !restored->mountedTape()) return false;
        // Load the earlier state while the current drive contains later writes.
        const auto earlier = main.restoreState(snapshot);
        if (earlier->mountedDisk(1)->image()[256] != 0x42 || earlier->mountedDisk(1)->imageRevision() != 0
            || main.mountedDisk(1)->image()[256] != 0xa5) return false;
    }
    auto corrupt = snapshot;
    corrupt[0] = 0;
    const auto now = main.cycles();
    const auto otherModel = writable ? Model::turbo30 : Model::x1ck;
    Machine other(otherModel, bootRom(otherModel), FontRom{});
    return rejects([&] { main.restoreState(corrupt); })
        && rejects([&] { main.restoreState(std::span(snapshot).first(snapshot.size() - 1)); })
        && rejects([&] { other.restoreState(snapshot); }) && main.cycles() == now;
}
}

int main() {
    try {
        if (!checkInitialAssist(true) || !checkInitialAssist(false)) {
            std::cerr << "Initial input assist did not finish on evidence or time limit\n";
            return 1;
        }
        if (check(Model::x1ck) && check(Model::turbo30)) return 0;
        std::cerr << "Snapshot round trip or media restoration failed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
