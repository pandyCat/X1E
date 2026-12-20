#pragma once

#include "disk_image.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace x1::test {
template <typename Rom>
Rom readRom(const std::filesystem::path& path) {
    Rom rom{};
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(rom.data()), std::streamsize(rom.size()))
        || file.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Cannot read ROM: " + path.string());
    }
    return rom;
}

inline DiskImage readDisk(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot open disk image: " + path.string());
    const std::vector<Byte> bytes{std::istreambuf_iterator<char>(stream), {}};
    return path.extension() == L".2d" ? DiskImage::fromRaw2D(bytes) : DiskImage::fromD88(bytes);
}
}
