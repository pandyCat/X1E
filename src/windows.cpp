#include "windows_devices.hpp"
#include "windows_resources.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
constexpr int displayWidth = 640;
constexpr int displayHeight = 480;
constexpr UINT_PTR frameTimer = 1;
constexpr unsigned frameMilliseconds = 16;

void readRom(const fs::path& path, std::span<x1::Byte> bytes) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw fs::filesystem_error("Cannot open ROM", path, std::make_error_code(std::errc::io_error));
    if (in.tellg() != std::streamoff(bytes.size())) {
        throw fs::filesystem_error("Expected a " + std::to_string(bytes.size()) + "-byte ROM", path,
            std::make_error_code(std::errc::invalid_argument));
    }
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()))) {
        throw fs::filesystem_error("Cannot read ROM", path, std::make_error_code(std::errc::io_error));
    }
}

std::vector<x1::Byte> readMedia(const fs::path& path, std::streamoff maxSize) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw fs::filesystem_error("Cannot open media image", path, std::make_error_code(std::errc::io_error));
    const auto size = in.tellg();
    if (size < std::streamoff(0) || size > maxSize) {
        throw fs::filesystem_error("Invalid media image size", path,
            std::make_error_code(std::errc::invalid_argument));
    }
    std::vector<x1::Byte> bytes(static_cast<std::size_t>(std::streamoff(size)));
    in.seekg(0);
    if (!bytes.empty() && !in.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(bytes.size()))) {
        throw fs::filesystem_error("Cannot read media image", path, std::make_error_code(std::errc::io_error));
    }
    return bytes;
}

x1::DiskImage readDisk(const fs::path& path) {
    const auto bytes = readMedia(path, 4 * 1024 * 1024);
    const auto extension = path.extension();
    if (extension == L".2d" || extension == L".2D") return x1::DiskImage::fromRaw2D(bytes);
    return x1::DiskImage::fromD88(bytes);
}

BITMAPINFO bitmapInfo(int width, int height) {
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    return info;
}

void writeBitmap(const fs::path& path, const x1::Frame& frame) {
    std::ofstream out(path, std::ios::binary);
    auto info = bitmapInfo(displayWidth, displayHeight);
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
    header.bfSize = header.bfOffBits + displayWidth * displayHeight * sizeof(std::uint32_t);
    out.write(reinterpret_cast<const char*>(&header), sizeof(header));
    out.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    for (int y = 0; y < displayHeight; ++y) {
        const auto offset = y * frame.height / displayHeight * frame.width;
        out.write(reinterpret_cast<const char*>(frame.pixels.data() + offset),
            displayWidth * sizeof(std::uint32_t));
    }
    out.close();
    if (!out) throw fs::filesystem_error("Cannot write screenshot", path, std::make_error_code(std::errc::io_error));
}

struct WindowState {
    x1::Machine& machine;
    x1::Frame frame;
    Clock::time_point updated;
    x1::WindowsGamepad gamepad{};
    x1::WindowsAudio audio{};
    std::uint64_t audioCycle{};
    std::exception_ptr failure{};
    x1::FastLoad fastLoad{x1::FastLoad::off};
    std::array<x1::GameKeyMask, 512> gameKeys{};
    HANDLE debugInput{};
    std::string debugLine;
    std::vector<x1::Word> breakpoints;
    bool discardDebugLine{}, paused{}, hitBreakpoint{}, skipBreakpoint{};
};

x1::GameKeyMask gameKeyFor(WPARAM key, bool extended) {
    using enum x1::GameKey;
    using x1::gameKeyBit;
    switch (key) {
    case 'Q': return gameKeyBit(q);
    case 'W': return gameKeyBit(w);
    case 'E': return gameKeyBit(e);
    case 'A': return gameKeyBit(a);
    case 'D': return gameKeyBit(d);
    case 'Z': return gameKeyBit(z);
    case 'X': return gameKeyBit(x);
    case 'C': return gameKeyBit(c);
    case VK_NUMPAD7: return gameKeyBit(keypad7);
    case VK_NUMPAD4: return gameKeyBit(keypad4);
    case VK_NUMPAD1: return gameKeyBit(keypad1);
    case VK_NUMPAD8: return gameKeyBit(keypad8);
    case VK_NUMPAD2: return gameKeyBit(keypad2);
    case VK_NUMPAD9: return gameKeyBit(keypad9);
    case VK_NUMPAD6: return gameKeyBit(keypad6);
    case VK_NUMPAD3: return gameKeyBit(keypad3);
    // With Num Lock off, the same keypad keys send non-extended navigation codes.
    case VK_HOME:  return extended ? 0 : gameKeyBit(keypad7);
    case VK_LEFT:  return extended ? 0 : gameKeyBit(keypad4);
    case VK_END:   return extended ? 0 : gameKeyBit(keypad1);
    case VK_UP:    return extended ? 0 : gameKeyBit(keypad8);
    case VK_DOWN:  return extended ? 0 : gameKeyBit(keypad2);
    case VK_PRIOR: return extended ? 0 : gameKeyBit(keypad9);
    case VK_RIGHT: return extended ? 0 : gameKeyBit(keypad6);
    case VK_NEXT:  return extended ? 0 : gameKeyBit(keypad3);
    case VK_ESCAPE:   return gameKeyBit(escape);
    case VK_DIVIDE:   return gameKeyBit(keypadDivide);
    case VK_SUBTRACT: return gameKeyBit(keypadMinus);
    case VK_ADD:      return gameKeyBit(keypadPlus);
    case VK_MULTIPLY: return gameKeyBit(keypadMultiply);
    case VK_TAB:      return gameKeyBit(tab);
    case VK_SPACE:    return gameKeyBit(space);
    case VK_RETURN:   return gameKeyBit(enter);
    default: return 0;
    }
}

void updateGameKeys(WindowState& state) {
    if (state.machine.model() != x1::Model::turbo30) return;
    auto pressed = state.gamepad.startHeld() ? x1::gameKeyBit(x1::GameKey::space) : 0;
    for (auto key : state.gameKeys) pressed |= key;
    state.machine.setGameKeys(pressed);
}

void updateGameKey(WindowState& state, WPARAM key, LPARAM flags, bool down) {
    if (state.machine.model() != x1::Model::turbo30) return;
    // Scan code plus the extended bit identifies the physical key across modifier changes.
    const auto physicalKey = (std::uintptr_t(flags) >> 16) & 0x1ff;
    auto& slot = state.gameKeys[physicalKey];
    const auto pressed = down ? gameKeyFor(key, (physicalKey & 0x100) != 0) : 0;
    if (pressed == slot) return;
    slot = pressed;
    updateGameKeys(state);
}

void pollGamepad(HWND window, WindowState& state) {
    if (GetForegroundWindow() == window) state.gamepad.poll(state.machine);
    else state.gamepad.clear(state.machine);
    updateGameKeys(state);
}

void debugSnapshot(const WindowState& state, const char* kind, unsigned address = 0,
    unsigned length = 0, bool mapped = false) {
    std::ostringstream reply;
    reply << "X1DBG " << kind << ' ' << (state.paused ? "paused" : "running") << ' '
        << std::hex << std::setw(4) << std::setfill('0') << state.machine.pc() << ' '
        << std::dec << state.machine.cycles() << ' ' << (state.hitBreakpoint ? "breakpoint" : "normal") << ' '
        << std::hex;
    if (state.breakpoints.empty()) reply << '-';
    for (const auto breakpoint : state.breakpoints) reply << std::setw(4) << breakpoint;
    if (length) {
        reply << ' ';
        for (unsigned offset = 0; offset < length; ++offset) {
            reply << std::setw(2) << unsigned(state.machine.inspectMemory(x1::Word(address + offset), mapped));
        }
    }
    std::cout << reply.str() << '\n' << std::flush;
}

void debugError(const char* message) {
    std::cout << "X1DBG error " << message << '\n' << std::flush;
}

void debugRegisters(const WindowState& state) {
    const auto registers = state.machine.registers();
    std::ostringstream reply;
    reply << "X1DBG registers" << std::hex << std::setfill('0')
        << " AF=" << std::setw(4) << registers.af
        << " BC=" << std::setw(4) << registers.bc
        << " DE=" << std::setw(4) << registers.de
        << " HL=" << std::setw(4) << registers.hl
        << " IX=" << std::setw(4) << registers.ix
        << " IY=" << std::setw(4) << registers.iy
        << " SP=" << std::setw(4) << registers.sp
        << " AF'=" << std::setw(4) << registers.alternateAf
        << " BC'=" << std::setw(4) << registers.alternateBc
        << " DE'=" << std::setw(4) << registers.alternateDe
        << " HL'=" << std::setw(4) << registers.alternateHl
        << " I=" << std::setw(2) << unsigned(registers.i)
        << " R=" << std::setw(2) << unsigned(registers.r)
        << " IM=" << registers.interruptMode
        << " IFF1=" << registers.iff1
        << " IFF2=" << registers.iff2;
    std::cout << reply.str() << '\n' << std::flush;
}

void debugCommand(WindowState& state, const std::string& line) {
    std::istringstream input(line);
    std::string command, extra;
    input >> command;
    unsigned address{}, length{};
    bool mapped{};
    if (command == "registers") {
        if (input >> extra) debugError("Invalid register request");
        else if (!state.paused) debugError("Pause X1E before reading registers");
        else debugRegisters(state);
        return;
    }
    if (command == "read") {
        std::string space;
        if (!(input >> space >> std::hex >> address >> length) || (input >> extra)
            || (space != "ram" && space != "cpu") || address >= 0x10000
            || !length || length > 0x100 || length > 0x10000 - address) {
            debugError("Invalid memory range or address space");
            return;
        }
        mapped = space == "cpu";
    } else if (command == "add" || command == "remove") {
        if (!(input >> std::hex >> address) || (input >> extra) || address >= 0x10000) {
            debugError("Invalid breakpoint address");
            return;
        }
        const auto found = std::ranges::find(state.breakpoints, x1::Word(address));
        if (command == "remove") {
            if (found != state.breakpoints.end()) state.breakpoints.erase(found);
        } else if (found == state.breakpoints.end()) {
            if (state.breakpoints.size() >= 64) {
                debugError("At most 64 breakpoints can be set");
                return;
            }
            state.breakpoints.push_back(x1::Word(address));
        }
    } else {
        if ((input >> extra) || (command != "pause" && command != "resume"
            && command != "status" && command != "step")) {
            debugError("Unknown debug command");
            return;
        }
        if (command == "pause") {
            state.paused = true;
            state.skipBreakpoint = false;
        } else if (command == "resume" && state.paused) {
            state.paused = false;
            state.skipBreakpoint = std::exchange(state.hitBreakpoint, false);
            state.updated = Clock::now();
            state.audioCycle = state.machine.cycles();
        } else if (command == "step") {
            if (!state.paused) {
                debugError("Pause X1E before stepping");
                return;
            }
            if (!state.machine.stepInstruction()) {
                debugError("The Z80 is halted");
                return;
            }
            state.hitBreakpoint = false;
            state.audioCycle = state.machine.cycles();
            state.machine.takeAudio();
        }
    }

    debugSnapshot(state, "ok", address, length, mapped);
}

void pollDebug(WindowState& state) {
    if (!state.debugInput) return;
    DWORD waiting{}, count{};
    std::array<char, 512> bytes{};
    if (!PeekNamedPipe(state.debugInput, nullptr, 0, nullptr, &waiting, nullptr)) {
        state.debugInput = nullptr;
        state.breakpoints.clear();
        state.paused = state.hitBreakpoint = state.skipBreakpoint = false;
        state.audioCycle = state.machine.cycles();
        state.updated = Clock::now();
        return;
    }
    if (!waiting || !ReadFile(state.debugInput, bytes.data(),
        std::min(waiting, DWORD(bytes.size())), &count, nullptr)) return;
    for (const auto byte : std::span(bytes).first(count)) {
        if (byte == '\n') {
            if (!state.discardDebugLine) debugCommand(state, state.debugLine);
            else std::cout << "X1DBG error Debug command too long\n" << std::flush;
            state.debugLine.clear();
            state.discardDebugLine = false;
        } else if (state.debugLine.size() == 128) {
            state.discardDebugLine = true;
        } else if (!state.discardDebugLine) {
            state.debugLine += byte;
        }
    }
}

void advanceWindow(WindowState& state, std::uint64_t cycle) {
    if (cycle <= state.machine.cycles()) return;
    if (!state.machine.runUntil(cycle, state.breakpoints, std::exchange(state.skipBreakpoint, false))) return;
    state.paused = state.hitBreakpoint = true;
    state.audioCycle = state.machine.cycles();
    debugSnapshot(state, "stop");
}

void queueAudio(HWND window, WindowState& state, unsigned count) {
    for (unsigned i = 0; i < count; ++i) {
        if (state.paused) {
            state.audio.submit(std::vector<std::int16_t>(x1::Psg::sampleRate * frameMilliseconds / 1000));
            continue;
        }
        pollGamepad(window, state);
        if (state.breakpoints.empty() && state.machine.runFastLoad(state.fastLoad)) {
            state.audioCycle = state.machine.cycles();
            // Keep the host audio queue paced while skipping the loader's audio.
            state.audio.submit(std::vector<std::int16_t>(x1::Psg::sampleRate * frameMilliseconds / 1000));
            continue;
        }
        state.machine.enableAudio();
        state.audioCycle += x1::Machine::clockHz * frameMilliseconds / 1000;
        advanceWindow(state, state.audioCycle);
        state.audio.submit(state.machine.takeAudio());
    }
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* creation = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creation->lpCreateParams));
    }
    auto* state = reinterpret_cast<WindowState*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    switch (message) {
    case MM_WOM_DONE:
        if (!state || !state->audio.active()) return 0;
        try {
            queueAudio(window, *state, state->audio.reclaim());
        } catch (...) {
            state->failure = std::current_exception();
            DestroyWindow(window);
        }
        return 0;
    case WM_TIMER:
        if (!state || wParam != frameTimer) break;
        try {
            pollDebug(*state);
            if (!state->paused && !state->audio.active()) {
                pollGamepad(window, *state);
                const auto now = Clock::now();
                const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - state->updated);
                state->updated = now;
                if (!state->breakpoints.empty() || !state->machine.runFastLoad(state->fastLoad)) {
                    const auto micros = std::min<std::int64_t>(elapsed.count(), 100'000);
                    advanceWindow(*state, state->machine.cycles() + micros * (x1::Machine::clockHz / 1'000'000));
                }
            }
            state->frame = state->machine.renderFrame();
            InvalidateRect(window, nullptr, FALSE);
        } catch (...) {
            state->failure = std::current_exception();
            DestroyWindow(window);
        }
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (state && !(lParam & (1L << 29))) updateGameKey(*state, wParam, lParam, true);
        if (state && wParam >= VK_F1 && wParam <= VK_F10 && !(lParam & (1L << 29))) {
            state->machine.pressFunctionKey(static_cast<unsigned>(wParam - VK_F1 + 1));
            return 0;
        }
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (state) updateGameKey(*state, wParam, lParam, false);
        break;
    case WM_KILLFOCUS:
        if (state) {
            state->gameKeys.fill(0);
            state->gamepad.clear(state->machine);
            updateGameKeys(*state);
        }
        break;
    case WM_CHAR:
        if (state && wParam > 0 && wParam < 128) {
            const auto ascii = static_cast<x1::Byte>(wParam);
            state->machine.pressKey(ascii >= 'a' && ascii <= 'z' ? x1::Byte(ascii - 'a' + 'A') : ascii);
        }
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        RECT rect{};
        GetClientRect(window, &rect);
        FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        if (state) {
            const auto width = std::min(rect.right, rect.bottom * 4 / 3);
            const auto height = width * 3 / 4;
            const auto& frame = state->frame;
            const auto info = bitmapInfo(frame.width, frame.height);
            SetStretchBltMode(dc, COLORONCOLOR);
            StretchDIBits(dc, (rect.right - width) / 2, (rect.bottom - height) / 2, width, height,
                0, 0, frame.width, frame.height, frame.pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
        }
        EndPaint(window, &paint);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(window, frameTimer);
        if (state) state->audio.close();
        PostQuitMessage(0);
        return 0;
    default: break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void showWindow(x1::Machine& machine, x1::FastLoad fastLoad, bool debugStdio, bool debugPaused) {
    constexpr wchar_t windowClass[] = L"SharpX1PocketIpl";
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSEXW description{};
    description.cbSize = sizeof(description);
    description.lpfnWndProc = windowProc;
    description.hInstance = instance;
    description.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_X1E));
    description.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_X1E), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
    description.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    description.lpszClassName = windowClass;
    if (!RegisterClassExW(&description)) throw std::runtime_error("Cannot register the display window");

    RECT size{0, 0, displayWidth, displayHeight};
    AdjustWindowRect(&size, WS_OVERLAPPEDWINDOW, FALSE);
    WindowState state{machine, machine.renderFrame(), Clock::now()};
    state.fastLoad = fastLoad;
    if (debugStdio) state.debugInput = GetStdHandle(STD_INPUT_HANDLE);
    state.paused = debugPaused;
    const auto title = machine.model() == x1::Model::turbo30 ? L"X1E - X1 turbo model 30 (CZ-852C)"
        : L"X1E - X1Ck (CZ-804C)";
    const auto window = CreateWindowW(windowClass, title,
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, size.right - size.left, size.bottom - size.top,
        nullptr, nullptr, instance, &state);
    if (!window) throw std::runtime_error("Cannot create the display window");
    if (!SetTimer(window, frameTimer, frameMilliseconds, nullptr)) {
        DestroyWindow(window);
        throw std::runtime_error("Cannot start the emulation timer");
    }
    ShowWindow(window, SW_SHOWNORMAL);
    // A debug launcher may hide the console via STARTUPINFO, which also affects the first ShowWindow.
    if (debugStdio && !IsWindowVisible(window)) ShowWindow(window, SW_SHOW);
    if (state.audio.open(window)) {
        state.audioCycle = machine.cycles();
        try {
            queueAudio(window, state, x1::WindowsAudio::queueDepth);
        } catch (...) {
            DestroyWindow(window);
            throw;
        }
    } else {
        std::cerr << "x1pocket: could not open the Windows audio output device\n";
    }

    MSG message{};
    BOOL result{};
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    if (state.failure) std::rethrow_exception(state.failure);
    if (result == -1) throw std::runtime_error("Cannot read Windows messages");
}

void usage() {
    std::cout << "Usage: x1pocket [--model x1ck|turbo30] --ipl <ROM file> --font <2 KiB file>\n"
        "       x1ck (default) uses a 4 KiB IPL. turbo30 uses a 32 KiB IPL/BIOS.\n"
        "       [--font16 <4 KiB ANK ROM for turbo30>]\n"
        "       [--kanji-dir <directory containing kanji1.rom through kanji4.rom>]\n"
        "       [--kanji-level2 <306176-byte ROM file for turbo30 with --kanji-dir>]\n"
        "       [--disk <image.d88 or image.2d>] [--real-time-disk]\n"
        "       [--disk1 <image.d88 or image.2d for drive 1>]\n"
        "       [--tape <image.tap>] [--real-time-tape]\n"
        "       [--debug-stdio] [--debug-paused] [--text] [--screenshot <file.bmp>] [--seconds <1-600>]\n"
        "Without --text or --screenshot, opens the emulator window.\n";
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        fs::path iplPath, fontPath, font16Path, kanjiDirectory, kanjiLevel2Path, diskPath, disk1Path, tapePath, screenshot;
        auto model = x1::Model::x1ck;
        bool dumpText = false, realTimeDisk = false, realTimeTape = false, debugStdio = false, debugPaused = false;
        unsigned seconds = 8;
        for (int i = 1; i < argc; ++i) {
            const std::wstring_view arg = argv[i];
            if (arg == L"--help" || arg == L"-h") {
                usage();
                return 0;
            }
            if (arg == L"--debug-paused") {
                debugPaused = debugStdio = true;
                continue;
            }
            if (arg == L"--debug-stdio") {
                debugStdio = true;
                continue;
            }
            if (arg == L"--text") {
                dumpText = true;
                continue;
            }
            if (arg == L"--real-time-tape") {
                realTimeTape = true;
                continue;
            }
            if (arg == L"--real-time-disk") {
                realTimeDisk = true;
                continue;
            }
            if (arg != L"--model" && arg != L"--ipl" && arg != L"--font" && arg != L"--font16"
                && arg != L"--kanji-dir" && arg != L"--kanji-level2" && arg != L"--disk" && arg != L"--disk1" && arg != L"--tape"
                && arg != L"--screenshot" && arg != L"--seconds") {
                throw std::invalid_argument("Unknown option");
            }
            if (++i == argc) throw std::invalid_argument("Missing option value");
            if (arg == L"--model") {
                const std::wstring_view value = argv[i];
                if (value == L"x1ck") model = x1::Model::x1ck;
                else if (value == L"turbo30") model = x1::Model::turbo30;
                else throw std::invalid_argument("--model must be x1ck or turbo30");
            }
            if (arg == L"--ipl") iplPath = argv[i];
            if (arg == L"--font") fontPath = argv[i];
            if (arg == L"--font16") font16Path = argv[i];
            if (arg == L"--kanji-dir") kanjiDirectory = argv[i];
            if (arg == L"--kanji-level2") kanjiLevel2Path = argv[i];
            if (arg == L"--disk") diskPath = argv[i];
            if (arg == L"--disk1") disk1Path = argv[i];
            if (arg == L"--tape") tapePath = argv[i];
            if (arg == L"--screenshot") screenshot = argv[i];
            if (arg == L"--seconds") {
                const std::wstring value = argv[i];
                std::size_t end{};
                const auto parsed = std::stoul(value, &end);
                if (end != value.size() || parsed < 1 || parsed > 600) {
                    throw std::invalid_argument("--seconds must be an integer from 1 to 600");
                }
                seconds = unsigned(parsed);
            }
        }
        if (debugStdio && (dumpText || !screenshot.empty()
            || GetFileType(GetStdHandle(STD_INPUT_HANDLE)) != FILE_TYPE_PIPE
            || GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) != FILE_TYPE_PIPE)) {
            throw std::invalid_argument("--debug-stdio requires a window and piped stdin/stdout");
        }
        if (iplPath.empty() || fontPath.empty()) {
            usage();
            return 2;
        }
        std::vector<x1::Byte> ipl(x1::iplSize(model));
        x1::FontRom font{};
        readRom(iplPath, ipl);
        readRom(fontPath, font);
        std::optional<x1::Font16Rom> font16;
        if (!font16Path.empty()) {
            if (model != x1::Model::turbo30) throw std::invalid_argument("--font16 requires --model turbo30");
            readRom(font16Path, font16.emplace());
        }
        std::vector<x1::Byte> kanji;
        std::array<fs::path, x1::KanjiRom::chipCount> kanjiPaths;
        if (!kanjiDirectory.empty()) {
            kanji.resize(x1::KanjiRom::size);
            for (unsigned chip = 0; chip < kanjiPaths.size(); ++chip) {
                kanjiPaths[chip] = kanjiDirectory / (L"kanji" + std::to_wstring(chip + 1) + L".rom");
                readRom(kanjiPaths[chip],
                    std::span(kanji).subspan(chip * x1::KanjiRom::chipSize, x1::KanjiRom::chipSize));
            }
        }
        std::vector<x1::Byte> kanjiLevel2;
        if (!kanjiLevel2Path.empty()) {
            if (model != x1::Model::turbo30 || kanjiDirectory.empty()) {
                throw std::invalid_argument("--kanji-level2 requires --model turbo30 and --kanji-dir");
            }
            kanjiLevel2.resize(x1::KanjiRom::level2PackedSize);
            readRom(kanjiLevel2Path, kanjiLevel2);
        }
        x1::Machine machine(model, ipl, font, font16 ? &*font16 : nullptr, kanji, kanjiLevel2);
        if (!diskPath.empty()) machine.mountDisk(readDisk(diskPath));
        if (!disk1Path.empty()) machine.mountDisk(readDisk(disk1Path), 1);
        if (!tapePath.empty()) machine.mountTape(readMedia(tapePath, 32 * 1024 * 1024));
        if (!dumpText && screenshot.empty()) {
            auto fastLoad = x1::FastLoad::off;
            if (!tapePath.empty()) {
                if (!realTimeTape) fastLoad = diskPath.empty() ? x1::FastLoad::tapeBoot : x1::FastLoad::tape;
            } else if (!diskPath.empty() && !realTimeDisk) {
                fastLoad = x1::FastLoad::disk;
            }
            showWindow(machine, fastLoad, debugStdio, debugPaused);
            return 0;
        }
        machine.runUntil(std::uint64_t(seconds) * x1::Machine::clockHz);
        if (dumpText) {
            std::cout << "PC=" << std::hex << std::setw(4) << std::setfill('0') << machine.pc()
                << std::dec << " cycles=" << machine.cycles() << '\n' << machine.screenText() << std::flush;
        }
        if (!screenshot.empty()) {
            if (fs::exists(screenshot)
                && (fs::equivalent(screenshot, iplPath) || fs::equivalent(screenshot, fontPath)
                    || (!font16Path.empty() && fs::equivalent(screenshot, font16Path))
                    || (!kanjiLevel2Path.empty() && fs::equivalent(screenshot, kanjiLevel2Path))
                    || std::ranges::any_of(kanjiPaths, [&](const fs::path& path) {
                        return !path.empty() && fs::equivalent(screenshot, path);
                    })
                    || (!diskPath.empty() && fs::equivalent(screenshot, diskPath))
                    || (!disk1Path.empty() && fs::equivalent(screenshot, disk1Path))
                    || (!tapePath.empty() && fs::equivalent(screenshot, tapePath)))) {
                throw std::invalid_argument("The screenshot must have a different path from the ROMs and media");
            }
            writeBitmap(screenshot, machine.renderFrame());
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "x1pocket: " << error.what() << '\n';
        return 1;
    }
}
