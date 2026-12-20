#pragma once

#include "disk_image.hpp"

#include <array>
#include <optional>

namespace x1 {

enum class DiskAccess { readOnly, sessionWrite };

// MB8877A register interface shared by the 2D drives.
class Floppy {
public:
    void mount(unsigned drive, DiskImage disk, DiskAccess access = DiskAccess::readOnly);
    void eject(unsigned drive);
    const DiskImage* mountedDisk(unsigned drive) const;
    Byte input(Word port, std::uint64_t now);
    void output(Word port, Byte value, std::uint64_t now);
    bool operationPending(std::uint64_t now) const;
    bool readingData(std::uint64_t now) const {
        return operation_ == Operation::read && now >= deadline_ && operationPending(now);
    }

private:
    friend class StateCodec;

    enum class Operation { idle, seek, read, write };
    struct Drive {
        std::optional<DiskImage> disk;
        std::uint64_t motorUntil{};
        int cylinder{};
        bool writeProtected{true};
    };

    std::array<Drive, 2> drives_{};
    DiskImage::Sector* transfer_{};
    std::vector<Byte> writeBuffer_;
    std::size_t offset_{};
    std::uint64_t deadline_{};
    Operation operation_{Operation::idle};
    Byte control_{}, track_{}, sector_{}, data_{}, command_{}, errors_{}, readResult_{};
    int target_{}, stepDirection_{1};
    bool typeOne_{true}, singleDensity_{};

    unsigned selectedDrive() const { return control_ & 3u; }
    unsigned byteCycles() const { return singleDensity_ ? 256u : 128u; }
    bool ready(std::uint64_t now) const;
    std::span<DiskImage::Sector> selectedTrack();
    void start(Byte command, std::uint64_t now);
    void startTransfer(Operation operation, std::uint64_t now);
    void completeSector(std::uint64_t now, Byte result);
    void update(std::uint64_t now);
    void finish(Byte errors);
};

}  // namespace x1
