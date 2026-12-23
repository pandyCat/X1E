#include "disk_image.hpp"

#include <algorithm>
#include <stdexcept>

namespace x1 {
namespace {
constexpr std::size_t tableStart = 0x20;
constexpr std::size_t legacyHeaderSize = 0x2a0;
constexpr std::size_t headerSize = 0x2b0;
constexpr std::size_t sectorHeaderSize = 16;

unsigned little16(std::span<const Byte> bytes, std::size_t pos) {
    return unsigned(bytes[pos]) | (unsigned(bytes[pos + 1]) << 8);
}

std::uint32_t little32(std::span<const Byte> bytes, std::size_t pos) {
    return little16(bytes, pos) | (std::uint32_t(little16(bytes, pos + 2)) << 16);
}
}

DiskImage DiskImage::fromD88(std::span<const Byte> bytes, bool keepImage) {
    if (bytes.size() < legacyHeaderSize) throw std::runtime_error("D88: truncated disk header");
    const auto diskSize = little32(bytes, 0x1c);
    if (diskSize > bytes.size()) throw std::runtime_error("D88: truncated disk data");
    if (diskSize != bytes.size()) throw std::runtime_error("D88: expected one disk image");
    if (bytes[0x1b] != 0) throw std::runtime_error("D88: the drive accepts 2D images");

    // Both header sizes can be identified without reading into the first track.
    std::size_t firstTrack = diskSize;
    for (std::size_t pos = tableStart; pos < legacyHeaderSize; pos += 4) {
        const auto offset = little32(bytes, pos);
        if (offset != 0) firstTrack = std::min(firstTrack, std::size_t(offset));
    }
    if (firstTrack == diskSize && diskSize > headerSize) {
        for (std::size_t pos = legacyHeaderSize; pos < headerSize; pos += 4) {
            const auto offset = little32(bytes, pos);
            if (offset != 0) firstTrack = std::min(firstTrack, std::size_t(offset));
        }
    }
    if (firstTrack != legacyHeaderSize && firstTrack != headerSize) {
        throw std::runtime_error("D88: invalid track table or missing first track");
    }

    struct TrackOffset {
        std::size_t offset, slot;
    };
    std::vector<TrackOffset> tracks;
    for (std::size_t pos = tableStart; pos < firstTrack; pos += 4) {
        const auto offset = little32(bytes, pos);
        // Some tools use end-of-disk as the sentinel for an empty track.
        if (offset == 0 || offset == diskSize) continue;
        if (offset < firstTrack || offset > diskSize) {
            throw std::runtime_error("D88: track offset outside disk");
        }
        tracks.push_back({offset, (pos - tableStart) / 4});
    }
    std::sort(tracks.begin(), tracks.end(), [](const auto& left, const auto& right) {
        return left.offset < right.offset;
    });

    DiskImage disk;
    disk.d88_ = true;
    disk.writeProtected_ = bytes[0x1a] != 0;
    for (std::size_t i = 0; i < tracks.size(); ++i) {
        auto pos = tracks[i].offset;
        const auto end = i + 1 < tracks.size() ? tracks[i + 1].offset : diskSize;
        if (end - pos < sectorHeaderSize) throw std::runtime_error("D88: invalid track extent");
        const auto count = little16(bytes, pos + 4);
        const auto possibleHeaders = (end - pos) / sectorHeaderSize;
        if (count == 0 || (end != diskSize && count > possibleHeaders)) {
            throw std::runtime_error("D88: invalid sector count");
        }
        auto& sectors = disk.tracks_[tracks[i].slot];
        sectors.reserve(std::min<std::size_t>(count, possibleHeaders));
        for (unsigned index = 0; index < count; ++index) {
            // Some images end after a complete sector while the last track still advertises more.
            if (pos == diskSize) break;
            if (end - pos < sectorHeaderSize || little16(bytes, pos + 4) != count) {
                throw std::runtime_error("D88: invalid sector header");
            }
            const auto size = little16(bytes, pos + 14);
            const auto start = pos + sectorHeaderSize;
            if (size > end - start) throw std::runtime_error("D88: sector extends past its track");
            const auto payload = bytes.subspan(start, size);
            sectors.push_back({bytes[pos], bytes[pos + 1], bytes[pos + 2], bytes[pos + 6],
                bytes[pos + 7], bytes[pos + 8], {payload.begin(), payload.end()}, start});
            pos = start + size;
        }
    }
    if (keepImage && !disk.writeProtected_) disk.image_.assign(bytes.begin(), bytes.end());
    return disk;
}

DiskImage DiskImage::fromRaw2D(std::span<const Byte> bytes, bool keepImage) {
    constexpr unsigned cylinders = 40;
    constexpr unsigned sides = 2;
    constexpr unsigned sectorsPerTrack = 16;
    constexpr unsigned sectorSize = 256;
    constexpr unsigned tracks = cylinders * sides;
    if (bytes.size() != tracks * sectorsPerTrack * sectorSize) {
        throw std::runtime_error("2D: expected a 327680-byte disk image");
    }

    DiskImage disk;
    if (keepImage) disk.image_.assign(bytes.begin(), bytes.end());
    std::size_t offset = 0;
    // The file stores side 0 then side 1 of each cylinder, in sector ID order.
    for (unsigned slot = 0; slot < tracks; ++slot) {
        auto& sectors = disk.tracks_[slot];
        sectors.reserve(sectorsPerTrack);
        for (unsigned id = 1; id <= sectorsPerTrack; ++id) {
            const auto payload = bytes.first(sectorSize);
            sectors.push_back({Byte(slot / sides), Byte(slot % sides), Byte(id), 0, 0, 0,
                {payload.begin(), payload.end()}, offset});
            offset += sectorSize;
            bytes = bytes.subspan(sectorSize);
        }
    }
    return disk;
}

std::span<DiskImage::Sector> DiskImage::track(unsigned cylinder, unsigned side) {
    if (cylinder >= tracks_.size() / 2 || side > 1) return {};
    return tracks_[cylinder * 2 + side];
}

void DiskImage::writeSector(Sector& sector, std::vector<Byte>& buffer, bool deleted) {
    sector.data.swap(buffer);
    sector.deleted = deleted ? 0x10 : 0;
    sector.status = 0;
    if (image_.empty()) return;

    // Patch the original bytes in place to retain the track layout and unused header fields.
    std::copy(sector.data.begin(), sector.data.end(), image_.begin() + sector.dataOffset);
    if (d88_) {
        const auto header = sector.dataOffset - sectorHeaderSize;
        image_[header + 7] = sector.deleted;
        image_[header + 8] = sector.status;
    }
    ++imageRevision_;
}

}  // namespace x1
