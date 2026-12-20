#include "floppy.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace x1 {
namespace {
constexpr Byte busy = 0x01;
constexpr Byte request = 0x02;
constexpr Byte lostData = 0x04;
constexpr Byte crcError = 0x08;
constexpr Byte notFound = 0x10;
constexpr Byte deletedRecord = 0x20;
constexpr Byte writeProtected = 0x40;
constexpr Byte notReady = 0x80;
constexpr unsigned cyclesPerMillisecond = 4'000;
}

void Floppy::mount(unsigned drive, DiskImage disk, DiskAccess access) {
    if (drive >= drives_.size()) throw std::out_of_range("Floppy drive must be 0 or 1");
    if (drive == selectedDrive()) finish(transfer_ ? lostData : 0);
    drives_[drive].writeProtected = access == DiskAccess::readOnly || disk.writeProtected();
    drives_[drive].disk = std::move(disk);
}

void Floppy::eject(unsigned drive) {
    if (drive >= drives_.size()) throw std::out_of_range("Floppy drive must be 0 or 1");
    if (drive == selectedDrive()) finish(transfer_ ? lostData : 0);
    drives_[drive].disk.reset();
    drives_[drive].writeProtected = true;
}

const DiskImage* Floppy::mountedDisk(unsigned drive) const {
    return drive < drives_.size() && drives_[drive].disk ? &*drives_[drive].disk : nullptr;
}

bool Floppy::ready(std::uint64_t now) const {
    const auto drive = selectedDrive();
    return drive < drives_.size() && drives_[drive].disk
        && ((control_ & 0x80) || now < drives_[drive].motorUntil);
}

bool Floppy::operationPending(std::uint64_t now) const {
    if (operation_ == Operation::seek) return now < deadline_;
    return transfer_ && ready(now) && now < deadline_ + byteCycles();
}

std::span<DiskImage::Sector> Floppy::selectedTrack() {
    const auto drive = selectedDrive();
    if (drive >= drives_.size() || !drives_[drive].disk) return {};
    return drives_[drive].disk->track(unsigned(drives_[drive].cylinder), (control_ >> 4) & 1);
}

void Floppy::finish(Byte errors) {
    operation_ = Operation::idle;
    transfer_ = nullptr;
    errors_ = errors;
}

void Floppy::startTransfer(Operation operation, std::uint64_t now) {
    const auto sectors = selectedTrack();
    const auto match = std::find_if(sectors.begin(), sectors.end(), [&](const auto& sector) {
        return sector.cylinder == track_ && sector.id == sector_ && bool(sector.density & 0x40) == singleDensity_
            && (!(command_ & 2) || sector.head == ((command_ >> 3) & 1));
    });
    if (match == sectors.end() || match->data.empty()) {
        finish(notFound);
        return;
    }
    transfer_ = &*match;
    offset_ = 0;
    readResult_ = Byte((match->status ? crcError : 0) | (match->deleted ? deletedRecord : 0));
    operation_ = operation;
    if (operation == Operation::write) writeBuffer_.resize(match->data.size());
    // Approximate the wait for a sector header. DD data bytes arrive every 32 us.
    deadline_ = now + cyclesPerMillisecond;
}

void Floppy::completeSector(std::uint64_t now, Byte result) {
    if ((command_ & 0x10) && !(result & crcError)) {
        ++sector_;
        startTransfer(operation_, now);
    } else {
        finish(result);
    }
}

void Floppy::start(Byte command, std::uint64_t now) {
    if ((command & 0xf0) == 0xd0) {
        if (operation_ == Operation::idle) typeOne_ = true;
        finish(0);
        return;
    }
    if (operation_ != Operation::idle) return;
    command_ = command;
    errors_ = 0;
    typeOne_ = (command & 0x80) == 0;

    if (typeOne_) {
        const auto drive = selectedDrive();
        if (drive >= drives_.size()) {
            finish(0);
            return;
        }
        const auto cylinder = drives_[drive].cylinder;
        const auto family = command >> 4;
        if (family == 0) {
            target_ = 0;
            stepDirection_ = -1;
        } else if (family == 1) {
            // SEEK emits a number of steps based on the controller's track register.
            target_ = cylinder + int(data_) - int(track_);
            if (data_ != track_) stepDirection_ = data_ > track_ ? 1 : -1;
        } else {
            if (family >= 4) stepDirection_ = family < 6 ? 1 : -1;
            target_ = cylinder + stepDirection_;
        }
        target_ = std::clamp(target_, 0, 39);
        constexpr unsigned stepMilliseconds[]{6, 12, 20, 30};
        const auto steps = unsigned(std::max(1, std::abs(target_ - cylinder)));
        deadline_ = now + steps * stepMilliseconds[command & 3] * cyclesPerMillisecond;
        operation_ = Operation::seek;
    } else if (!ready(now)) {
        finish(0);
    } else if ((command & 0xe0) == 0x80) {
        startTransfer(Operation::read, now);
    } else if (((command & 0xe0) == 0xa0 || (command & 0xf0) == 0xf0)
        && drives_[selectedDrive()].writeProtected) {
        finish(writeProtected);
    } else if ((command & 0xe0) == 0xa0) {
        startTransfer(Operation::write, now);
    } else {
        finish(notFound);
    }
}

void Floppy::update(std::uint64_t now) {
    if (operation_ == Operation::seek && now >= deadline_) {
        auto& cylinder = drives_[selectedDrive()].cylinder;
        const auto family = command_ >> 4;
        if (family == 0) track_ = 0;
        else if (family == 1) track_ = data_;
        else if ((command_ & 0x10) && target_ != cylinder) track_ = Byte(track_ + stepDirection_);
        cylinder = target_;
        const auto sectors = selectedTrack();
        const auto verify = std::find_if(sectors.begin(), sectors.end(), [&](const auto& sector) {
            return sector.cylinder == track_ && bool(sector.density & 0x40) == singleDensity_;
        });
        finish((command_ & 4) && verify == sectors.end() ? notFound : 0);
    } else if (transfer_) {
        if (!ready(now)) finish(0);
        else if (now >= deadline_ + byteCycles()) finish(lostData);
    }
}

Byte Floppy::input(Word port, std::uint64_t now) {
    update(now);
    switch (port) {
    case 0x0ff8: {
        Byte status = Byte(errors_ | (ready(now) ? 0 : notReady));
        if (operation_ != Operation::idle) status |= busy;
        if (typeOne_) {
            const auto drive = selectedDrive();
            if (ready(now) && drives_[drive].writeProtected) status |= writeProtected;
            if (drive < drives_.size() && drives_[drive].cylinder == 0) status |= 4;
            if (ready(now) && (command_ & 8)) status |= 0x20;
            if (ready(now) && now % (200 * cyclesPerMillisecond) < cyclesPerMillisecond) status |= 2;
        } else if (transfer_ && now >= deadline_) {
            status |= request;
        }
        return status;
    }
    case 0x0ff9: return track_;
    case 0x0ffa: return sector_;
    case 0x0ffb:
        if (operation_ == Operation::read && now >= deadline_) {
            data_ = transfer_->data[offset_++];
            deadline_ += byteCycles();
            if (offset_ == transfer_->data.size()) completeSector(now, readResult_);
        }
        return data_;
    case 0x0ffc:
    case 0x0ffd:
        if (operation_ == Operation::idle) singleDensity_ = port == 0x0ffc;
        break;
    default: break;
    }
    return 0xff;
}

void Floppy::output(Word port, Byte value, std::uint64_t now) {
    update(now);
    switch (port) {
    case 0x0ff8: start(value, now); break;
    case 0x0ff9: track_ = value; break;
    case 0x0ffa: sector_ = value; break;
    case 0x0ffb:
        data_ = value;
        if (operation_ == Operation::write && now >= deadline_) {
            writeBuffer_[offset_++] = value;
            deadline_ += byteCycles();
            if (offset_ == writeBuffer_.size()) {
                // Commit only complete sectors. An aborted transfer leaves the old data intact.
                drives_[selectedDrive()].disk->writeSector(*transfer_, writeBuffer_, (command_ & 1) != 0);
                completeSector(now, 0);
            }
        }
        break;
    case 0x0ffc: {
        const auto drive = selectedDrive();
        const bool driveChanged = (value & 3u) != drive;
        const bool sideChanged = ((control_ ^ value) & 0x10) != 0;
        if (transfer_ && (driveChanged || sideChanged)) finish(lostData);
        else if (operation_ == Operation::seek && driveChanged) finish(0);
        if (drive < drives_.size() && (control_ & 0x80) && (driveChanged || !(value & 0x80))) {
            drives_[drive].motorUntil = now + 1'000 * cyclesPerMillisecond;
        }
        control_ = value;
        break;
    }
    default: break;
    }
}

}  // namespace x1
