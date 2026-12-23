#include "machine.hpp"

#include <algorithm>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace {
bool checkInputAssist() {
    x1::InputAssist assist;
    assist.instruction(0xed, 0x78, 0, 0); // IN A,(C)
    assist.input(x1::InputAssist::keyboard);
    assist.instruction(0x32, 0x20, 0xc0, 0); // LD (C020h),A
    assist.instruction(0x3e, 'Q', 0, 0);     // unrelated immediate
    assist.instruction(0xfe, 'Q', 0, 0);
    assist.instruction(0x3a, 0x20, 0xc0, 0); // LD A,(C020h)
    assist.instruction(0xb7, 0, 0, 0);       // OR A
    assist.instruction(0xfe, 'X', 0, 0);     // CP 'X'
    assist.instruction(0xed, 0x58, 0, 0);    // IN E,(C)
    assist.input(x1::InputAssist::gameMiddle);
    assist.instruction(0xcb, 0x4b, 0, 0);    // BIT 1,E (keypad 6)
    assist.instruction(0xed, 0x78, 0, 0);
    assist.input(x1::InputAssist::joystick);
    if (!assist.joystickRead || assist.joystickUsed) return false;
    assist.instruction(0xe6, 0x60, 0, 0);    // AND trigger lines
    return assist.keyboardRead && assist.keyCodes.count() == 1 && assist.keyCodes.test('X')
        && assist.gameKeys == x1::gameKeyBit(x1::GameKey::keypad6) && assist.joystickUsed;
}

bool checkIplOpcodeWait() {
    constexpr x1::Byte program[]{
        0x01, 0x00, 0x1e, // LD BC,1E00h: one opcode fetch and two operand reads.
        0xed, 0x79,       // OUT (C),A: two opcode fetches, then deselect the IPL.
    };
    x1::IplRom ipl{};
    std::copy(std::begin(program), std::end(program), ipl.begin());
    x1::Machine machine(ipl, x1::FontRom{});
    machine.runUntil(1);
    if (machine.cycles() != 11) return false;
    machine.runUntil(12);
    if (machine.cycles() != 25) return false;
    machine.runUntil(26); // NOP in RAM with no wait state.
    return machine.cycles() == 29;
}

bool checkCassetteEndSensor() {
    constexpr auto clock = x1::Machine::clockHz;
    std::array<x1::Byte, 0x29> image{};
    std::copy_n("TAPE", 4, image.begin());
    image[0x1b] = 1;
    image[0x1c] = image[0x20] = 8;

    x1::Cassette tape(clock);
    if (tape.sensors(0) != 0) return false;
    tape.mount(image, 0);
    tape.command(2, 0);
    tape.command(1, clock / 2);
    if (tape.status(clock) != 1 || tape.sensors(clock) != 0x07) return false;
    tape.command(2, clock);
    const auto end = 3 * clock / 2;
    if (tape.sensors(end - 1) != 0x07 || tape.sensors(end) != 0x06) return false;
    tape.command(4, end);
    return tape.sensors(end + 1) == 0x07;
}

bool checkCassetteForwardSearch() {
    constexpr auto clock = x1::Machine::clockHz;
    std::array<x1::Byte, 0x28 + 12> image{};
    std::copy_n("TAPE", 4, image.begin());
    image[0x1b] = 1;
    image[0x1c] = 8;  // One packed byte per second.
    image[0x20] = 96;
    std::fill_n(image.begin() + 0x28, 3, 0x55);
    std::fill_n(image.begin() + 0x28 + 9, 3, 0xaa);

    x1::Cassette tape(clock);
    tape.mount(image, 0);
    tape.command(5, 0);
    if (!(tape.portB(clock / 4) & 0x40) || tape.status(clock / 4) != 5) return false;
    if ((tape.portB(clock / 2) & 0x40) || tape.status(clock / 2) != 1) return false;
    tape.command(2, clock / 2);
    // APSS stops after four seconds of the gap, leaving two seconds before the next recording.
    if (tape.portB(clock) & 2) return false;
    return (tape.portB(5 * clock / 2) & 2) && !(tape.portB(5 * clock / 2 + clock / 8) & 2);
}

bool checkCassetteReverseSearch() {
    constexpr auto clock = x1::Machine::clockHz;
    constexpr auto headerSize = 0x28;
    // Three recordings, with gaps from 3 to 12 seconds and from 14 to 16 seconds.
    constexpr x1::Byte samples[]{0x55, 0x55, 0x55, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        0xaa, 0xaa, 0, 0, 0x55, 0x55, 0x55};
    std::array<x1::Byte, headerSize + sizeof(samples)> image{};
    std::copy_n("TAPE", 4, image.begin());
    image[0x1b] = 1;
    image[0x1c] = 8;
    image[0x20] = sizeof(samples) * 8;
    std::copy(std::begin(samples), std::end(samples), image.begin() + headerSize);

    x1::Cassette tape(clock);
    tape.mount(image, 0);
    tape.command(3, 0);
    constexpr auto searchStart = 17 * clock / 16;  // Fast-forward into the third recording.
    constexpr auto searchStop = searchStart + 9 * clock / 16;  // Tape time 8 s, four seconds into the long gap.
    tape.command(6, searchStart);
    if (tape.status(searchStop - 1) != 6 || !(tape.portB(searchStop - 1) & 0x40)
        || !tape.moving(searchStop - 1)) return false;
    if (tape.status(searchStop) != 1 || (tape.portB(searchStop) & 0x41) != 1
        || tape.moving(searchStop)) return false;

    auto repeat = tape;
    tape.command(2, searchStop);
    if ((tape.portB(searchStop + 4 * clock - 1) & 2) || !(tape.portB(searchStop + 4 * clock) & 2)
        || (tape.portB(searchStop + 4 * clock + clock / 8) & 2)) return false;

    // A new search from inside the gap passes it and stops at the start of the tape.
    repeat.command(6, searchStop);
    constexpr auto atStart = searchStop + 8 * clock / 16;
    if (repeat.status(atStart - 1) != 6 || repeat.status(atStart) != 1) return false;
    repeat.command(6, atStart);
    if (repeat.status(atStart) != 1 || (repeat.portB(atStart) & 0x40)) return false;
    repeat.command(2, atStart);
    if ((repeat.portB(atStart) & 2) || !(repeat.portB(atStart + clock / 8) & 2)) return false;

    // Just inside the second recording, skip its own lead-in and reach the first recording.
    tape.mount(image, 0);
    tape.command(3, 0);
    constexpr auto nearStart = 25 * clock / 32;  // Tape time 12.5 s.
    constexpr auto previousStart = 2 * nearStart;
    tape.command(6, nearStart);
    return tape.status(previousStart - 1) == 6 && tape.status(previousStart) == 1;
}

bool checkFastTapeStopsAtInput() {
    constexpr auto frameCycles = x1::Machine::clockHz / 60;
    constexpr x1::Byte program[]{
        0x01, 0x00, 0x19,
        0x3e, 0xe9, 0xed, 0x79, 0x3e, 2, 0xed, 0x79, // Play
        0x3e, 0xe9, 0xed, 0x79, 0x3e, 1, 0xed, 0x79, // Stop
        0x06, 0x1c, 0x3e, 14, 0xed, 0x79,
        0x05, 0xed, 0x78, 0x76,                     // Poll joystick 1 and halt
    };
    x1::IplRom rom{};
    std::copy(std::begin(program), std::end(program), rom.begin());
    x1::Machine machine(rom, x1::FontRom{});
    if (machine.runFastLoad(x1::FastLoad::tapeBoot)) return false;

    std::array<x1::Byte, 0x29> image{};
    std::copy_n("TAPE", 4, image.begin());
    image[0x1b] = 1;
    image[0x1c] = image[0x20] = 8;
    machine.mountTape(image);
    if (machine.runFastLoad(x1::FastLoad::tape) || machine.cycles() != 0) return false;

    machine.enableAudio();
    if (!machine.runFastLoad(x1::FastLoad::tapeBoot) || !machine.takeAudio().empty()) return false;
    const auto stopped = machine.cycles();
    if (stopped < frameCycles || stopped >= frameCycles + 5 || machine.runFastLoad(x1::FastLoad::tapeBoot)
        || machine.cycles() != stopped) return false;

    machine.enableAudio();
    machine.runUntil(stopped + frameCycles);
    const auto samples = machine.takeAudio().size();
    if (samples < 799 || samples > 801) return false;
    const auto running = machine.cycles();
    machine.ejectTape();
    if (machine.mountedTape()) return false;
    machine.mountTape(image, false);
    return machine.mountedTape() && !machine.runFastLoad(x1::FastLoad::tapeBoot) && machine.cycles() == running;
}

bool checkFastDiskStopsAtInput() {
    constexpr auto frameCycles = x1::Machine::clockHz / 60;
    constexpr x1::Byte program[]{
        0x01, 0xfc, 0x0f, 0x3e, 0x80, 0xed, 0x79, // Start motor on drive 0
        0x0e, 0xfa, 0x3e, 1, 0xed, 0x79,           // Select sector 1
        0x0e, 0xf8, 0x3e, 0x80, 0xed, 0x79,        // Read sector
        0x01, 0x00, 0x1c, 0x3e, 14, 0xed, 0x79,
        0x05, 0xed, 0x78, 0x76,                     // Poll joystick 1 and halt
    };
    x1::IplRom rom{};
    std::copy(std::begin(program), std::end(program), rom.begin());
    x1::Machine machine(rom, x1::FontRom{});
    if (machine.runFastLoad(x1::FastLoad::disk)) return false;

    std::vector<x1::Byte> image(327'680);
    machine.mountDisk(x1::DiskImage::fromRaw2D(image));
    if (machine.runFastLoad(x1::FastLoad::off) || machine.cycles() != 0) return false;
    if (machine.runFastLoad(x1::FastLoad::tapeBoot) || machine.cycles() != 0) return false;
    if (!machine.runFastLoad(x1::FastLoad::disk | x1::FastLoad::tapeBoot)) return false;
    const auto stopped = machine.cycles();
    return stopped >= frameCycles && stopped < frameCycles + 5
        && !machine.runFastLoad(x1::FastLoad::disk) && machine.cycles() == stopped;
}

bool checkFastTapeSwitchAtRuntime() {
    constexpr auto frameCycles = x1::Machine::clockHz / 60;
    constexpr x1::Byte play[]{0x01, 0x00, 0x19, 0x3e, 0xe9, 0xed, 0x79, 0x3e, 2, 0xed, 0x79, 0x76};
    x1::IplRom rom{};
    std::copy(std::begin(play), std::end(play), rom.begin());
    x1::Machine machine(rom, x1::FontRom{});
    std::array<x1::Byte, 0x28 + 120> image{};
    std::copy_n("TAPE", 4, image.begin());
    image[0x1b] = 1;
    image[0x1c] = 8;
    image[0x20] = 0xc0;
    image[0x21] = 3; // 960 samples at 8 Hz.
    machine.mountTape(image, false);
    machine.runUntil(frameCycles);
    const auto normal = machine.cycles();
    if (machine.runFastLoad(x1::FastLoad::disk) || machine.cycles() != normal) return false;
    if (!machine.runFastLoad(x1::FastLoad::disk | x1::FastLoad::tapeBoot) || !machine.takeAudio().empty()) return false;

    const auto spedUp = machine.cycles();
    if (spedUp <= normal || machine.runFastLoad(x1::FastLoad::disk) || machine.cycles() != spedUp) return false;
    machine.enableAudio();
    machine.runUntil(spedUp + frameCycles);
    const auto samples = machine.takeAudio().size();
    return samples >= 799 && samples <= 801 && machine.mountedTape()
        && machine.runFastLoad(x1::FastLoad::tapeBoot);
}

bool checkFloppyDrives() {
    constexpr auto millisecond = x1::Machine::clockHz / 1'000;
    constexpr auto cylinderSize = 2 * 16 * 256;
    std::vector<x1::Byte> image(40 * cylinderSize);
    x1::Floppy floppy;
    image[cylinderSize] = 0x31;
    floppy.mount(0, x1::DiskImage::fromRaw2D(image));
    image[0] = 0x42;
    floppy.mount(1, x1::DiskImage::fromRaw2D(image));

    floppy.output(0x0ffc, 0x80, 0); // Motor on, drive 0.
    floppy.output(0x0ffb, 1, 0);
    floppy.output(0x0ff8, 0x10, 0); // Seek drive 0 to cylinder 1.
    if (floppy.input(0x0ff9, 6 * millisecond) != 1) return false;

    floppy.output(0x0ffc, 0x81, 6 * millisecond);
    floppy.output(0x0ff9, 0, 6 * millisecond); // Set the shared track register for drive 1.
    floppy.output(0x0ffa, 1, 6 * millisecond);
    floppy.output(0x0ff8, 0x80, 6 * millisecond);
    if (floppy.input(0x0ffb, 7 * millisecond) != 0x42) return false;

    // Switch while a sector still has unread bytes, then read from drive 0's retained cylinder.
    floppy.output(0x0ffc, 0x80, 7 * millisecond);
    if ((floppy.input(0x0ff8, 7 * millisecond) & 1) != 0) return false;
    floppy.output(0x0ff9, 1, 7 * millisecond);
    floppy.output(0x0ff8, 0x80, 7 * millisecond);
    floppy.eject(1);  // Ejecting the other drive must leave this transfer active.
    if (floppy.mountedDisk(1) || floppy.input(0x0ffb, 8 * millisecond) != 0x31) return false;

    floppy.eject(0);
    if (floppy.mountedDisk(0) || floppy.input(0x0ff8, 8 * millisecond) != 0x84) return false;
    image[cylinderSize] = 0x53;
    floppy.mount(0, x1::DiskImage::fromRaw2D(image));
    floppy.output(0x0ff8, 0x80, 8 * millisecond);
    return floppy.input(0x0ffb, 9 * millisecond) == 0x53;
}

bool checkFloppyWrite() {
    constexpr auto millisecond = x1::Machine::clockHz / 1'000;
    constexpr unsigned byteCycles = 128;
    constexpr x1::Word status = 0x0ff8;
    constexpr x1::Word data = 0x0ffb;
    constexpr unsigned sectorSize = 256;
    const std::vector<x1::Byte> image(327'680, 0x42);
    x1::Floppy floppy;
    floppy.mount(0, x1::DiskImage::fromRaw2D(image));
    floppy.mount(1, x1::DiskImage::fromRaw2D(image, true), x1::DiskAccess::sessionWrite);
    floppy.output(0x0ffc, 0x80, 0);
    floppy.output(0x0ffa, 1, 0);
    floppy.output(status, 0xa0, 0);
    if (floppy.input(status, 0) != 0x40) return false;

    floppy.output(0x0ffc, 0x81, 0);
    floppy.output(status, 0, 0);
    auto now = 6 * millisecond;
    if (floppy.input(status, now) & 0x40) return false;
    floppy.output(status, 0xa0, now);
    if (floppy.input(status, now) != 0x01) return false;
    now += millisecond;
    for (unsigned i = 0; i < sectorSize; ++i) {
        if (floppy.input(status, now) != 0x03) return false;
        floppy.output(data, x1::Byte(i), now);
        now += byteCycles;
    }
    if (floppy.input(status, now) != 0) return false;

    // A missed byte request must leave the completed sector available for a retry.
    floppy.output(status, 0xa0, now);
    now += millisecond;
    floppy.output(data, 0xff, now);
    now += 2 * byteCycles;
    if (floppy.input(status, now) != 0x04) return false;
    const auto* disk = floppy.mountedDisk(1);
    if (disk->imageRevision() != 1 || disk->image().size() != image.size()
        || !std::equal(disk->image().begin() + sectorSize, disk->image().end(), image.begin() + sectorSize)) {
        return false;
    }
    // Simulate the next session mounting the persisted bytes.
    floppy.mount(1, x1::DiskImage::fromRaw2D(disk->image()));
    floppy.output(status, 0x80, now);
    now += millisecond;
    for (unsigned i = 0; i < sectorSize; ++i) {
        if (floppy.input(data, now) != x1::Byte(i)) return false;
        now += byteCycles;
    }
    floppy.output(0x0ffc, 0x80, now);
    floppy.output(status, 0x80, now);
    return floppy.input(data, now + millisecond) == 0x42;
}

bool checkD88ShortFinalTrack() {
    constexpr std::size_t header = 0x2b0;
    constexpr std::size_t sector = 16 + 256;
    std::vector<x1::Byte> image(header + 2 * sector);
    image[0x1c] = x1::Byte(image.size());
    image[0x1d] = x1::Byte(image.size() >> 8);
    image[0x20] = x1::Byte(header);
    image[0x21] = x1::Byte(header >> 8);
    for (unsigned index = 0; index < 2; ++index) {
        const auto offset = header + index * sector;
        image[offset + 2] = x1::Byte(index + 1);
        image[offset + 3] = 1;
        image[offset + 4] = 14;
        image[offset + 15] = 1; // 256-byte payload.
        image[offset + 16] = x1::Byte(0x41 + index);
    }
    auto disk = x1::DiskImage::fromD88(image);
    const auto track = disk.track(0, 0);
    if (track.size() != 2 || track[1].id != 2 || track[1].data.front() != 0x42) return false;

    image.pop_back();
    image[0x1c] = x1::Byte(image.size());
    image[0x1d] = x1::Byte(image.size() >> 8);
    try {
        x1::DiskImage::fromD88(image);
        return false;
    } catch (const std::runtime_error&) {
        return true;
    }
}

bool checkD88WriteProtection() {
    constexpr std::size_t headerSize = 0x2b0;
    std::array<x1::Byte, headerSize + 16 + 1> image{};
    image[0x1a] = 0x10; // Write-protection flag.
    image[0x1c] = x1::Byte(image.size());
    image[0x1d] = x1::Byte(image.size() >> 8);
    image[0x20] = x1::Byte(headerSize);
    image[0x21] = x1::Byte(headerSize >> 8);
    image[headerSize + 2] = 1;  // Sector ID.
    image[headerSize + 4] = 1;  // One sector on this track.
    image[headerSize + 8] = 0xb0; // Source sector reports a data error.
    image[headerSize + 9] = 0x55; // Unrelated header byte must round-trip.
    image[headerSize + 14] = 1; // One payload byte.
    x1::Floppy floppy;
    floppy.mount(1, x1::DiskImage::fromD88(image, true), x1::DiskAccess::sessionWrite);
    floppy.output(0x0ffc, 0x81, 0);
    floppy.output(0x0ffa, 1, 0);
    floppy.output(0x0ff8, 0xa0, 0);
    if (floppy.input(0x0ff8, 0) != 0x40 || !floppy.mountedDisk(1)->image().empty()) return false;

    image[0x1a] = 0;
    floppy.mount(1, x1::DiskImage::fromD88(image, true), x1::DiskAccess::sessionWrite);
    floppy.output(0x0ff8, 0xa1, 0); // Write a deleted data mark.
    floppy.output(0x0ffb, 0x7e, 4'000);
    if (floppy.input(0x0ff8, 4'000) != 0) return false;
    const auto* disk = floppy.mountedDisk(1);
    if (disk->imageRevision() != 1) return false;
    image[headerSize + 7] = 0x10;
    image[headerSize + 8] = 0;
    image.back() = 0x7e;
    if (!std::equal(image.begin(), image.end(), disk->image().begin(), disk->image().end())) return false;
    floppy.mount(1, x1::DiskImage::fromD88(disk->image()));
    floppy.output(0x0ff8, 0x80, 4'000);
    return floppy.input(0x0ffb, 8'000) == 0x7e && floppy.input(0x0ff8, 8'000) == 0x20;
}

bool checkIplMapping() {
    // Display the byte read from IPL address 1234h, then run the bank check from RAM.
    constexpr x1::Byte program[]{
        0x01, 0x00, 0x18, 0x3e, 0x01, 0xed, 0x79, 0x0c, 0x3e, 0x02, 0xed, 0x79,
        0x0d, 0x3e, 0x06, 0xed, 0x79, 0x0c, 0x3e, 0x01, 0xed, 0x79,
        0x3a, 0x34, 0x12, 0x01, 0x00, 0x30, 0xed, 0x79,
        0x21, 0x00, 0x01, 0x11, 0x00, 0x90, 0x01, 0x1f, 0x00, 0xed, 0xb0, 0xc3, 0x00, 0x90,
    };
    constexpr x1::Byte bankCheck[]{
        0x01, 0x01, 0x1a, 0xed, 0x78, 0xcb, 0x67, 0x20, 0x15, // PPI bit 4 must be low with IPL visible.
        0x01, 0x00, 0x1e, 0xed, 0x79,                         // Switch reads to the underlying RAM.
        0x01, 0x01, 0x1a, 0xed, 0x78, 0xcb, 0x67, 0x28, 0x07, // PPI bit 4 must be high after the switch.
        0x3e, 'Y', 0x01, 0x01, 0x30, 0xed, 0x79, 0x76,
    };
    x1::IplRom ipl{};
    std::copy(std::begin(program), std::end(program), ipl.begin());
    std::copy(std::begin(bankCheck), std::end(bankCheck), ipl.begin() + 0x100);
    ipl[0x234] = 'C';
    x1::TurboIplRom turboIpl{};
    std::copy(ipl.begin(), ipl.end(), turboIpl.begin());
    turboIpl[0x1234] = 'T';
    x1::FontRom font{};

    x1::Machine ck(ipl, font);
    x1::Machine turbo(x1::Model::turbo30, turboIpl, font);
    ck.runUntil(2'000);
    turbo.runUntil(2'000);
    return ck.screenText() == "CY\n" && turbo.screenText() == "TY\n";
}

bool checkHeldKey() {
    constexpr x1::Byte program[]{
        0x31, 0x00, 0xff,                                     // LD SP,FF00h
        0x01, 0x00, 0x18, 0x3e, 0x01, 0xed, 0x79,
        0x0c, 0x3e, 0x18, 0xed, 0x79,                         // CRTC R1 = 24 columns
        0x0d, 0x3e, 0x06, 0xed, 0x79,
        0x0c, 0x3e, 0x01, 0xed, 0x79,                         // CRTC R6 = 1 row
        0x21, 0x00, 0x00, 0x01, 0x00, 0x19,
        0x3e, 0xe4, 0xed, 0x79, 0x3e, 0x08, 0xed, 0x79,       // Enable keyboard interrupts
        0xed, 0x56, 0xfb, 0x76, 0x18, 0xfd,                   // IM 1; EI; halt loop
    };
    constexpr x1::Byte interrupt[]{
        0x01, 0x00, 0x19, 0xed, 0x78, 0xe6, 0xc2,
        0x07, 0x07, 0xc6, 'A', 0x5f, 0xed, 0x78, 0x57,       // Read both bytes; encode TEN, KIN, and SFT
        0x06, 0x30, 0x4d, 0x7b, 0xed, 0x79, 0x2c,             // Write the status marker
        0x4d, 0x7a, 0xed, 0x79, 0x2c,                         // Write the key code
        0xfb, 0xed, 0x4d,
    };
    x1::IplRom rom{};
    std::copy(std::begin(program), std::end(program), rom.begin());
    std::copy(std::begin(interrupt), std::end(interrupt), rom.begin() + 0x38);
    x1::Machine machine(rom, x1::FontRom{});
    machine.runUntil(1'000);
    machine.setHeldKey(' ');
    machine.runUntil(x1::Machine::clockHz / 2);
    if (machine.screenText() != "K\n") return false; // No release interrupt while held.
    machine.setHeldKey(0);
    machine.runUntil(machine.cycles() + 1'000);
    if (machine.screenText() != "K L\n") return false;
    machine.setHeldKey(' ');
    machine.setHeldKey(0);
    machine.runUntil(machine.cycles() + 1'000);
    if (machine.screenText() != "K L K L\n") return false;

    // F9 and lowercase y share a code byte. Their status and release events must remain distinct.
    machine.setHeldKey('y');
    machine.setHeldFunctionKey(9);
    machine.setHeldKey(0);
    machine.runUntil(machine.cycles() + 1'000);
    if (machine.screenText() != "K L K L KyAyL\n") return false;

    // The main row and keypad report the same ASCII with different TEN flags.
    machine.setHeldKey('9');
    machine.setHeldKey('9', true);
    machine.runUntil(machine.cycles() + 1'000);
    if (machine.screenText() != "K L K L KyAyL K9I9\n") return false;
    machine.setHeldKey(0);
    machine.runUntil(machine.cycles() + 1'000);
    return machine.screenText() == "K L K L KyAyL K9I9L\n";
}

bool checkTurboGameKeys() {
    // Display the three reply bytes as A-P nibbles, followed by the idle flag as 'a'.
    constexpr x1::Byte program[]{
        0x01, 0x00, 0x18, 0x3e, 0x01, 0xed, 0x79, 0x0c, 0x3e, 0x07, 0xed, 0x79,
        0x0d, 0x3e, 0x06, 0xed, 0x79, 0x0c, 0x3e, 0x01, 0xed, 0x79, // 7 columns, 1 row
        0x01, 0x00, 0x19, 0x3e, 0xe3, 0xed, 0x79,                   // Request game keys
        0x21, 0x00, 0x30, 0x16, 0x03,                               // VRAM address and byte count
        0x01, 0x01, 0x1a, 0xed, 0x78, 0xcb, 0x6f, 0x20, 0xfa,       // Wait for bit 5 to clear
        0x01, 0x00, 0x19, 0xed, 0x78, 0x5f,                         // Read reply byte
        0x0f, 0x0f, 0x0f, 0x0f, 0xe6, 0x0f, 0xc6, 'A', 0x44, 0x4d, 0xed, 0x79, 0x2c,
        0x7b, 0xe6, 0x0f, 0xc6, 'A', 0x44, 0x4d, 0xed, 0x79, 0x2c, // Output both nibbles
        0x15, 0x20, 0xd7,                                           // Repeat for all three bytes
        0x01, 0x01, 0x1a, 0xed, 0x78, 0xe6, 0x20, 0xc6, 'A', 0x44, 0x4d, 0xed, 0x79,
        0x18, 0xbc,                                                 // Poll again
    };
    x1::TurboIplRom rom{};
    std::copy(std::begin(program), std::end(program), rom.begin());
    x1::Machine machine(x1::Model::turbo30, rom, x1::FontRom{});
    using x1::GameKey;
    using x1::gameKeyBit;
    const auto check = [&](x1::GameKeyMask keys, std::string_view expected) {
        machine.setGameKeys(keys);
        machine.runUntil(machine.cycles() + 2'000);
        return machine.screenText() == expected;
    };
    constexpr auto letters = gameKeyBit(GameKey::q) | gameKeyBit(GameKey::x);
    constexpr auto move = gameKeyBit(GameKey::keypad6);
    constexpr auto space = gameKeyBit(GameKey::space);
    return check(0, "AAAAAAa\n")
        && check(letters | move | space, "ICACACa\n")
        && check(letters | space, "ICAAACa\n")             // Release only keypad 6.
        && check(gameKeyBit(GameKey::q) | space, "IAAAACa\n") // Release only X.
        && check(space, "AAAAACa\n")
        && check(0, "AAAAAAa\n");
}

bool checkPsg() {
    constexpr auto clock = x1::Machine::clockHz;
    x1::Psg psg(clock);
    const auto write = [&](x1::Byte reg, x1::Byte value) {
        psg.select(reg);
        psg.write(value, 0);
    };
    psg.setJoystick(0, x1::joyUp | x1::joyRight | x1::joyTrigger1);
    psg.setJoystick(1, x1::joyTrigger2);
    write(14, 0xa5);
    if (psg.read() != 0xd6) return false;
    psg.select(15);
    if (psg.read() != 0xbf) return false;
    write(7, 0x40);
    psg.select(14);
    if (psg.read() != 0xa5) return false;
    write(7, 0x3e);
    psg.setJoystick(0, 0);
    psg.select(14);
    if (psg.read() != 0xff) return false;

    write(0, 125); // 1 kHz on channel A, with noise gated off.
    write(8, 15);
    psg.enableAudio(0);
    const auto tone = psg.takeAudio(clock / 100);
    if (tone.size() != 480 || tone[23] <= 0 || tone[47] >= 0 || tone[71] <= 0) return false;

    x1::Psg effects(clock);
    const auto set = [&](x1::Byte reg, x1::Byte value) {
        effects.select(reg);
        effects.write(value, 0);
    };
    set(6, 12);
    set(7, 0x37); // Noise on channel A, with tone gated off.
    set(8, 0x10);
    set(11, 32);
    set(13, 9); // Decay once and hold at zero.
    effects.enableAudio(0);
    const auto noise = effects.takeAudio(clock / 20);
    const auto [minimum, maximum] = std::minmax_element(noise.begin(), noise.end());
    return noise.size() == 2400 && *minimum < -100 && *maximum > 1000
        && std::all_of(noise.end() - 100, noise.end(), [](auto sample) { return sample == 0; });
}

bool checkVideo() {
    x1::FontRom font{};
    x1::Video video(font, x1::Machine::clockHz);
    const auto crtc = [&](x1::Byte reg, x1::Byte value) {
        video.output(0x1800, reg, 0);
        video.output(0x1801, value, 0);
    };
    crtc(0, 3); // Four character clocks per line, with two columns displayed.
    crtc(1, 2);
    crtc(4, 1);
    crtc(6, 1);
    crtc(9, 7);
    crtc(13, 9);
    // The CRTC points at the hidden row's first cell at scanlines 8 and 9.
    constexpr unsigned line8 = 73;
    constexpr unsigned line9 = 81;
    video.output(0x380b, 4, 0);
    video.output(0x3009, 4, 0);
    video.output(0x2809, 0x27, 0);
    video.output(0x1500, 0x80, line8);
    video.output(0x1600, 0x40, line8);
    video.output(0x1700, 0x20, line8);
    video.output(0x1700, 0x10, line9);

    if (video.input(0x1700, line8) != 0x20 || video.input(0x1700, line9) != 0x10) return false;
    if ((video.videoPins(line8) & 0x80) != 0 || (video.videoPins(0) & 0x80) == 0) return false;

    // GRAM color 4 is mapped to magenta. First draw it behind the PCG.
    video.output(0xc009, 0x90, 0);
    video.output(0x1000, 0xba, 0);
    video.output(0x1100, 0xdc, 0);
    video.output(0x1200, 0xe0, 0);
    auto frame = video.render(0);
    if (frame.pixels[0] != 0x0000ff || frame.pixels[1] != 0xff0000 || frame.pixels[2] != 0x00ff00
        || frame.pixels[3] != 0xff00ff || frame.pixels[frame.width + 3] != 0x00ff00) return false;

    // Prioritize that GRAM color and confirm the 40-column pixel width.
    video.output(0x1300, 0x10, 0);
    video.setPpiC(0x40);
    frame = video.render(0);
    if (frame.pixels[0] != 0xff00ff || frame.pixels[1] != 0xff00ff || frame.pixels[2] != 0xff0000) return false;

    video.setPpiC(0x60);
    video.setPpiC(0x40);
    video.output(0x0012, 0xa5, 0);
    if (video.input(0x4012, 0) != 0xa5 || video.input(0x8012, 0) != 0xa5
        || video.input(0xc012, 0) != 0xa5) return false;
    video.output(0x4012, 0x91, 0);
    return video.input(0x4012, 0) == 0x91 && video.input(0x8012, 0) == 0xa5;
}

bool checkTurboKanji() {
    const auto clock = x1::Machine::clockHz;
    std::vector<x1::Byte> first(x1::KanjiRom::size);
    first[3 * x1::KanjiRom::chipSize + 16] = 0x20; // Left half of level 1 glyph 001h.
    std::vector<x1::Byte> second(x1::KanjiRom::level2PackedSize);
    // Shift-JIS offsets in the packed file, and the turbo addresses of those glyphs.
    constexpr std::array samples{
        std::pair{0x271e0u, 0x1001u}, std::pair{0x35d80u, 0x15deu},
        std::pair{0x35e00u, 0x11e1u}, std::pair{0x469e0u, 0x1c01u},
        std::pair{0x46de0u, 0x1e01u}, std::pair{0x471e0u, 0x1d01u}
    };
    for (const auto& [offset, glyph] : samples) {
        second[offset] = 0x80;
        second[offset + 31] = x1::Byte(glyph >> 8);
    }
    const x1::KanjiRom rom(first, second);
    const x1::KanjiRom firstOnly(first);
    for (const auto& [offset, glyph] : samples) {
        if (rom.readTurbo(glyph, 0, false) != 0x80 || rom.readTurbo(glyph, 0, true) != 0
            || rom.readTurbo(glyph, 15, true) != (glyph >> 8)) return false;
    }
    if (rom.readTurbo(0x1000, 0, false) != 0 || firstOnly.readTurbo(0x1001, 0, false) != 0xff) return false;

    const x1::FontRom font{};
    for (const auto* kanji : {&firstOnly, &rom}) {
        x1::Video video(font, clock, true, nullptr, kanji);
        video.output(0x1800, 1, 0);  // Display two columns.
        video.output(0x1801, 2, 0);
        video.output(0x1800, 6, 0);  // Display one row.
        video.output(0x1801, 1, 0);
        video.output(0x1800, 9, 0);  // Use 16 rasters per cell.
        video.output(0x1801, 15, 0);
        video.output(0x1fd0, 0x64, 0);
        video.output(0x37ff, 1, 0);
        video.output(0x3fff, 0x80, 0);
        if (video.input(0x1400, 0) != 0x20) return false;
        video.output(0x3fff, 0xd0, 0);
        if (video.input(0x140f, 0) != (kanji->hasLevel2() ? 0x10 : 0xff)) return false;
        video.output(0x2000, 7, 0);
        video.output(0x2001, 7, 0);
        video.output(0x3000, 1, 0);
        video.output(0x3001, 1, 0);
        video.output(0x3800, 0x80, 0);
        video.output(0x3801, 0x90, 0);
        const auto frame = video.render(0);
        if (frame.pixels[2] != 0xffffff || frame.pixels[0] != 0
            || frame.pixels[8] != (kanji->hasLevel2() ? 0xffffffu : 0u)) return false;
    }
    return true;
}

bool checkTurboVideo() {
    x1::FontRom font{};
    x1::Font16Rom font16{};
    font['A' * 8 + 2] = 0x10;
    font16['A' * 16 + 5] = 0x08;
    x1::Video video(font, x1::Machine::clockHz, true, &font16);
    const auto crtc = [&](x1::Byte reg, x1::Byte value) {
        video.output(0x1800, reg, 0);
        video.output(0x1801, value, 0);
    };
    crtc(0, 3);
    crtc(1, 2);
    crtc(4, 1);
    crtc(6, 1);
    crtc(9, 15);

    // In fast mode, the upper PCG slot wins and the port selects the raster.
    video.output(0x27ff, 0x20, 0);
    video.output(0x37ff, 4, 0);
    video.output(0x23ff, 0x20, 0);
    video.output(0x33ff, 9, 0);
    video.output(0x35ff, 'A', 0);
    video.output(0x1fd0, 0x20, 0);
    video.output(0x1504, 0x80, 0);
    if (video.input(0x1505, 11) != 0x80 || video.input(0x1506, 11) != 0
        || video.input(0x1405, 11) != 0x10 || video.pcgWaitCycles(0x1500, 0, false) == 0) return false;

    // A 16-line glyph uses an even/odd pair of PCG codes and every low port bit.
    video.output(0x3fff, 0x10, 0);
    video.output(0x1fd0, 0x64, 0);
    video.output(0x1609, 0x40, 0);
    if (video.input(0x1609, 11) != 0x40 || video.input(0x1608, 11) != 0
        || video.input(0x1405, 11) != 0x08) return false;
    video.output(0x3000, 4, 0);
    video.output(0x2000, 0x27, 0);
    video.output(0x3800, 0x10, 0);
    auto frame = video.render(0);
    if (frame.height != 200 || frame.pixels[frame.width * 2] != 0x0000ff
        || frame.pixels[frame.width * 9 + 1] != 0xff0000) return false;

    // Access and display banks can be selected separately. In 400-line mode,
    // bit 1 chooses between interleaving the banks and doubling a bank's raster.
    video.output(0x1fd0, 0x00, 0);
    video.output(0x4001, 0x80, 0);
    video.output(0x1fd0, 0x10, 0);
    video.output(0x8001, 0x80, 0);
    if (video.input(0x4001, 0) != 0 || video.input(0x8001, 0) != 0x80) return false;
    video.output(0x1fd0, 0x18, 0);
    if (video.render(0).pixels[8] != 0xff0000) return false;
    video.output(0x1fd0, 0x01, 0);
    frame = video.render(0);
    if (frame.height != 400 || frame.pixels[8] != 0x0000ff || frame.pixels[frame.width + 8] != 0xff0000) return false;
    video.output(0x1fd0, 0x0b, 0);
    frame = video.render(0);
    if (frame.pixels[8] != 0xff0000 || frame.pixels[frame.width + 8] != 0xff0000) return false;

    crtc(6, 25);
    video.output(0x1fd0, 0x1b, 0);
    video.output(0xb831, 0x80, 0);
    frame = video.render(0);
    if (frame.pixels[399 * frame.width + 8] != 0xff0000) return false;

    // In 16-raster cells, graphics raster 9 starts at offset 9 * 0x400.
    video.output(0x1fd0, 0x04, 0);
    video.output(0x6401, 0x80, 0);
    frame = video.render(0);
    return frame.pixels[9 * frame.width + 8] == 0x0000ff;
}
}

int main() {
    if (!checkIplOpcodeWait()) {
        std::cerr << "X1Ck IPL opcode fetches did not apply the expected wait states\n";
        return 1;
    }
    if (!checkInputAssist()) {
        std::cerr << "Guest input evidence did not follow keyboard, game-key or joystick data\n";
        return 1;
    }
    if (!checkCassetteEndSensor()) {
        std::cerr << "Cassette sensor confused a stopped tape with the end of the tape\n";
        return 1;
    }
    if (!checkCassetteForwardSearch()) {
        std::cerr << "Forward cassette program search failed to stop in the recorded gap\n";
        return 1;
    }
    if (!checkCassetteReverseSearch()) {
        std::cerr << "Reverse cassette program search failed to find the gap or tape start\n";
        return 1;
    }
    if (!checkFastTapeStopsAtInput()) {
        std::cerr << "Fast tape loading did not yield to joystick polling and normal audio\n";
        return 1;
    }
    if (!checkFastDiskStopsAtInput()) {
        std::cerr << "Fast disk loading did not yield to joystick polling\n";
        return 1;
    }
    if (!checkFastTapeSwitchAtRuntime()) {
        std::cerr << "Runtime fast-load changes affected the wrong device or failed to restore normal audio\n";
        return 1;
    }
    if (!checkFloppyDrives()) {
        std::cerr << "Floppy drive selection, cylinder position or transfer isolation failed\n";
        return 1;
    }
    if (!checkFloppyWrite() || !checkD88WriteProtection()) {
        std::cerr << "Floppy sector writes, aborted transfers or write protection failed\n";
        return 1;
    }
    if (!checkD88ShortFinalTrack()) {
        std::cerr << "D88 short final track handling failed\n";
        return 1;
    }
    if (!checkIplMapping()) {
        std::cerr << "X1Ck or turbo IPL address mapping or bank status failed\n";
        return 1;
    }
    if (!checkHeldKey()) {
        std::cerr << "Held keyboard input or the order of press and release interrupts failed\n";
        return 1;
    }
    if (!checkTurboGameKeys()) {
        std::cerr << "Turbo E3h game-key reply, release isolation or ready flag failed\n";
        return 1;
    }
    if (!checkTurboKanji()) {
        std::cerr << "Turbo kanji ROM selection, glyph mapping or video output failed\n";
        return 1;
    }

    // Program one text cell, poll the keyboard sub-CPU, and write the key to VRAM.
    constexpr x1::Byte program[]{
        0x01, 0x00, 0x18, 0x3e, 0x01, 0xed, 0x79, 0x0c, 0xed, 0x79, // CRTC R1 = 1 column
        0x0d, 0x3e, 0x06, 0xed, 0x79, 0x0c, 0x3e, 0x01, 0xed, 0x79, // CRTC R6 = 1 row
        0x01, 0x00, 0x20, 0x3e, 0x07, 0xed, 0x79,                   // White on black
        0x01, 0x00, 0x19, 0x3e, 0xe6, 0xed, 0x79, 0xed, 0x78, 0xed, 0x78,
        0xed, 0x78,                                             // Read the latched key again.
        0x01, 0x00, 0x30, 0xed, 0x79, 0x76,                         // Write ASCII; halt
    };
    x1::IplRom rom{};
    x1::FontRom font{};
    std::copy(std::begin(program), std::end(program), rom.begin());
    font['A' * 8] = 0x80;

    x1::Machine machine(rom, font);
    machine.pressKey('A');
    machine.runUntil(1'000);
    const auto frame = machine.renderFrame();
    if (machine.screenText() != "A\n" || frame.width != 640 || frame.height != 200
        || frame.pixels[0] != 0x00ffffff || frame.pixels[1] != 0) {
        std::cerr << "The Z80 program did not render the key through CRTC, text VRAM and font ROM\n";
        return 1;
    }
    if (!checkVideo()) {
        std::cerr << "Video raster addressing, PCG, bitmap color or layer priority failed\n";
        return 1;
    }
    if (!checkTurboVideo()) {
        std::cerr << "Turbo fast PCG or graphics bank addressing failed\n";
        return 1;
    }
    if (!checkPsg()) {
        std::cerr << "PSG joystick registers, tone or noise envelope failed\n";
        return 1;
    }
}
