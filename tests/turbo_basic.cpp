#include "machine.hpp"
#include "media_files.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
void checkListing(x1::Machine& machine, unsigned drive, std::string_view filename) {
    const std::string device = std::to_string(drive) + ':';
    const auto previousScreen = machine.screenText();
    for (const auto key : "FILES\"" + device + "\"\r") {
        machine.pressKey(x1::Byte(key));
        machine.runUntil(machine.cycles() + x1::Machine::clockHz / 8);
    }
    machine.runUntil(machine.cycles() + 3ull * x1::Machine::clockHz);
    const auto screen = machine.screenText();
    const auto position = screen.rfind("\nFILES\"" + device + "\"\n");
    std::string_view listing = screen;
    if (position != std::string::npos) {
        listing.remove_prefix(position);
        const auto path = "\nPath name \"" + device + "/\"\n";
        if (listing.find(path) == std::string_view::npos) {
            throw std::runtime_error("Missing FILES path for drive " + std::to_string(drive) + "\n" + screen);
        }
    }
    // A long directory can scroll the command and path off the screen.
    const bool fresh = position != std::string::npos || previousScreen.find(filename) == std::string::npos;
    const auto filePosition = listing.find(filename);
    if (fresh && filePosition != std::string_view::npos
        && listing.find("\nOk\n", filePosition) != std::string_view::npos) return;
    throw std::runtime_error("Unexpected FILES output for drive " + std::to_string(drive) + "\n" + screen);
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc != 5 && argc != 6) {
            throw std::invalid_argument("Expected IPL, 8x8 font, 8x16 font, boot disk and optional drive 1 disk paths");
        }
        const auto ipl = x1::test::readRom<x1::TurboIplRom>(argv[1]);
        const auto font = x1::test::readRom<x1::FontRom>(argv[2]);
        const auto font16 = x1::test::readRom<x1::Font16Rom>(argv[3]);
        x1::Machine machine(x1::Model::turbo30, ipl, font, &font16);
        machine.mountDisk(x1::test::readDisk(argv[4]));
        if (argc == 6) machine.mountDisk(x1::test::readDisk(argv[5]), 1);
        machine.runUntil(12ull * x1::Machine::clockHz);
        const auto startup = machine.screenText();
        if (startup.find("\nOk\nNEWON\n\n") == std::string::npos) {
            std::cerr << "HuBASIC did not reach the NEWON input prompt\n" << startup;
            return 1;
        }

        machine.pressKey('\r');
        machine.runUntil(14ull * x1::Machine::clockHz);
        const auto ready = machine.screenText();
        if (ready.find("\nOk\nNEWON\nOk\n") == std::string::npos) {
            std::cerr << "HuBASIC did not display a fresh Ok after Enter\n" << ready;
            return 1;
        }
        if (argc == 6) {
            checkListing(machine, 1, "1:BASIC CZ8FB01.V10");
            checkListing(machine, 0, "0:BASIC CZ8FB02.Sys");
            checkListing(machine, 1, "1:BASIC CZ8FB01.V10");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
