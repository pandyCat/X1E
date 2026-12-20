#pragma once

#include "z80.hpp"

#include <array>
#include <span>
#include <vector>

namespace x1 {

class DiskImage {
public:
    struct Sector {
        Byte cylinder, head, id, density, deleted, status;
        std::vector<Byte> data;
        std::size_t dataOffset;
    };

    static DiskImage fromD88(std::span<const Byte> bytes, bool keepImage = false);
    static DiskImage fromRaw2D(std::span<const Byte> bytes, bool keepImage = false);
    std::span<Sector> track(unsigned cylinder, unsigned side);
    bool writeProtected() const { return writeProtected_; }
    void writeSector(Sector& sector, std::vector<Byte>& buffer, bool deleted);
    std::span<const Byte> image() const { return image_; }
    std::uint64_t imageRevision() const { return imageRevision_; }

private:
    friend class StateCodec;

    std::array<std::vector<Sector>, 164> tracks_;
    std::vector<Byte> image_;
    std::uint64_t imageRevision_{};
    bool writeProtected_{};
    bool d88_{};
};

}  // namespace x1
