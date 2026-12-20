#include "machine.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace x1 {
namespace {
constexpr std::uint32_t magic = 0x54533158; // X1ST, little endian
constexpr std::uint16_t format = 2;

void require(bool valid) {
    if (!valid) throw std::runtime_error("Invalid or incompatible X1 state");
}

template <class Archive>
class Fields {
public:
    template <class... T> void operator()(T&... values) { (field(values), ...); }

private:
    template <class T, std::size_t N>
    void field(std::array<T, N>& values) {
        for (auto& value : values) field(value);
    }

    template <class T>
    void field(T& value) {
        auto& archive = static_cast<Archive&>(*this);
        if constexpr (std::is_same_v<T, bool>) {
            Byte encoded = value;
            archive.integer(encoded);
            require(encoded <= 1);
            if constexpr (Archive::reading) value = encoded != 0;
        } else if constexpr (std::is_enum_v<T>) {
            auto encoded = static_cast<std::underlying_type_t<T>>(value);
            field(encoded);
            if constexpr (Archive::reading) value = static_cast<T>(encoded);
        } else if constexpr (std::is_same_v<T, float>) {
            std::uint32_t encoded{};
            static_assert(sizeof(encoded) == sizeof(value) && std::numeric_limits<float>::is_iec559);
            std::memcpy(&encoded, &value, sizeof(encoded));
            archive.integer(encoded);
            if constexpr (Archive::reading) std::memcpy(&value, &encoded, sizeof(value));
        } else {
            auto encoded = static_cast<std::make_unsigned_t<T>>(value);
            archive.integer(encoded);
            if constexpr (Archive::reading) value = static_cast<T>(encoded);
        }
    }
};

class Writer : public Fields<Writer> {
public:
    static constexpr bool reading = false;
    std::vector<Byte> data;

    template <class T> void integer(T value) {
        for (unsigned i = 0; i < sizeof(T); ++i) data.push_back(Byte(value >> (i * 8)));
    }

    void blob(std::vector<Byte>& bytes, std::uint32_t limit) {
        require(bytes.size() <= limit);
        integer(std::uint32_t(bytes.size()));
        data.insert(data.end(), bytes.begin(), bytes.end());
    }
};

class Reader : public Fields<Reader> {
public:
    static constexpr bool reading = true;
    explicit Reader(std::span<const Byte> bytes) : bytes_(bytes) {}

    template <class T> void integer(T& value) {
        require(bytes_.size() >= sizeof(T));
        std::uint64_t decoded = 0;
        for (unsigned i = 0; i < sizeof(T); ++i) decoded |= std::uint64_t(bytes_[i]) << (i * 8);
        bytes_ = bytes_.subspan(sizeof(T));
        value = static_cast<T>(decoded);
    }

    void blob(std::vector<Byte>& bytes, std::uint32_t limit) {
        std::uint32_t size{};
        integer(size);
        require(size <= limit && size <= bytes_.size());
        bytes.assign(bytes_.begin(), bytes_.begin() + size);
        bytes_ = bytes_.subspan(size);
    }

    bool complete() const { return bytes_.empty(); }

private:
    std::span<const Byte> bytes_;
};
}

class StateCodec {
public:
    template <class Archive> static void transfer(Archive& ar, Machine& m) {
        auto signature = magic;
        auto version = format;
        auto model = Byte(m.model_);
        ar(signature, version, model);
        require(signature == magic && (version == 1 || version == format) && model == Byte(m.model_));

        auto& cpu = m.cpu_;
        ar(cpu.pc_, cpu.sp_, cpu.ix_, cpu.iy_, cpu.a_, cpu.f_, cpu.b_, cpu.c_, cpu.d_, cpu.e_, cpu.h_, cpu.l_, cpu.i_, cpu.r_,
            cpu.alternateA_, cpu.alternateF_, cpu.alternateB_, cpu.alternateC_, cpu.alternateD_, cpu.alternateE_,
            cpu.alternateH_, cpu.alternateL_, cpu.interruptMode_, cpu.interruptDelay_, cpu.iff1_, cpu.iff2_, cpu.halted_, cpu.cycles_);
        ar(m.ram_, m.calendar_, m.time_, m.keyReleaseCycle_, m.tapeBootUntil_, m.tapeIdleUntil_, m.diskBootUntil_,
            m.diskIdleUntil_, m.diskInputUntil_, m.subCommand_, m.subArguments_, m.interruptVector_, m.gameKeys_, m.tvCommand_,
            m.iplEnabled_, m.keyInterrupt_, m.kanjiAddress_, m.kanjiSelected_, m.bootMediaRead_, m.programStarted_);
        ar(m.key_.code, m.key_.status, m.requestedKey_.code, m.requestedKey_.status, m.heldKey_.code, m.heldKey_.status);
        queue(ar, m.subReply_, 256, [&](Byte& byte) { ar(byte); });
        queue(ar, m.keyStates_, 65'536, [&](Machine::Key& key) { ar(key.code, key.status); });
        require(cpu.interruptMode_ <= 2 && cpu.interruptDelay_ <= 2 && cpu.cycles_ < (std::uint64_t{1} << 48)
            && m.subArguments_ <= 6);

        auto& v = m.video_;
        ar(v.text_, v.attributes_, v.kanjiAttributes_, v.pcg_, v.graphics_, v.crtc_, v.palette_, v.priority_,
            v.crtcRegister_, v.ppiC_, v.screenControl_, v.simultaneousWrite_);
        auto& p = m.psg_;
        ar(p.registers_, p.joystick_, p.toneCounters_, p.toneHigh_, p.noiseCounter_, p.envelopeCounter_, p.envelopeLevel_,
            p.envelopeStep_, p.noiseRegister_, p.selected_, p.envelopeAttack_, p.envelopeHolding_, p.audioEnabled_,
            p.time_, p.nextTick_, p.nextSample_, p.sampleArea_, p.level_, p.dc_);
        require(p.selected_ < 16 && p.envelopeLevel_ < 16 && p.envelopeStep_ <= 16 && p.level_ >= 0 && p.level_ <= 30'000
            && std::isfinite(p.dc_) && std::abs(p.dc_) <= 32'768 && p.sampleArea_ >= 0 && p.sampleArea_ <= 120'000'000'000LL);
        if (p.audioEnabled_) {
            require(p.time_ <= cpu.cycles_ * Psg::sampleRate && p.nextTick_ > p.time_ && p.nextSample_ > p.time_
                && p.nextTick_ - p.time_ <= 16 * Psg::sampleRate && p.nextSample_ - p.time_ <= Machine::clockHz);
        }

        auto& tape = m.cassette_;
        bool tapeMounted = tape.mounted();
        ar(tapeMounted);
        require(tapeMounted == tape.mounted());
        if (tapeMounted) {
            ar(tape.position_, tape.lastCycle_, tape.searchEnd_, tape.transport_, tape.endOfTapeBreak_);
            require(tape.position_ <= tape.end_ && tape.lastCycle_ <= cpu.cycles_
                && Byte(tape.transport_) >= 1 && Byte(tape.transport_) <= 6);
            if (tape.transport_ == Cassette::Transport::searchForward) {
                require(tape.searchEnd_ >= tape.position_ && tape.searchEnd_ <= tape.end_);
            }
            if (tape.transport_ == Cassette::Transport::searchReverse) require(tape.searchEnd_ <= tape.position_);
        }
        floppy(ar, m.floppy_);
        if (version >= 2) ar(m.subOutputLatch_);
    }

    static std::unique_ptr<Machine> restore(const Machine& source, std::span<const Byte> state) {
        const auto& video = source.video_;
        auto candidate = std::unique_ptr<Machine>(new Machine(source, Machine::StateRestore{}, video.font_,
            video.font16_ ? &*video.font16_ : nullptr));
        candidate->floppy_.drives_ = source.floppy_.drives_;
        candidate->cassette_ = source.cassette_;
        Reader reader(state);
        transfer(reader, *candidate);
        require(reader.complete() && candidate->programStarted_);
        return candidate;
    }

private:
    template <class Archive, class T, class Element>
    static void queue(Archive& ar, std::deque<T>& values, std::uint32_t limit, Element element) {
        auto count = std::uint32_t(values.size());
        ar(count);
        require(count <= limit);
        if constexpr (Archive::reading) values.resize(count);
        for (auto& value : values) element(value);
    }

    template <class Archive> static void floppy(Archive& ar, Floppy& fd) {
        for (auto& drive : fd.drives_) {
            bool present = drive.disk.has_value();
            ar(present, drive.motorUntil, drive.cylinder);
            require(present == drive.disk.has_value() && drive.cylinder >= 0 && drive.cylinder < 40);
            if (!present || drive.writeProtected) continue;
            auto& disk = *drive.disk;
            const auto expectedSize = disk.image_.size();
            require(expectedSize > 0);
            std::vector<Byte> image;
            if constexpr (!Archive::reading) image = disk.image_;
            ar.blob(image, 4 * 1024 * 1024);
            require(image.size() == expectedSize);
            if constexpr (Archive::reading) {
                auto restored = disk.d88_ ? DiskImage::fromD88(image, true) : DiskImage::fromRaw2D(image, true);
                require(!restored.writeProtected());
                disk = std::move(restored);
            }
        }

        auto offset = std::uint32_t(fd.offset_);
        ar(offset, fd.deadline_, fd.operation_, fd.control_, fd.track_, fd.sector_, fd.data_, fd.command_, fd.errors_,
            fd.readResult_, fd.target_, fd.stepDirection_, fd.typeOne_, fd.singleDensity_);
        require(fd.operation_ <= Floppy::Operation::write && fd.target_ >= 0 && fd.target_ < 40
            && (fd.stepDirection_ == 1 || fd.stepDirection_ == -1));
        if (fd.operation_ != Floppy::Operation::idle) require(fd.selectedDrive() < fd.drives_.size());
        const bool reading = fd.operation_ == Floppy::Operation::read;
        const bool writing = fd.operation_ == Floppy::Operation::write;
        if constexpr (Archive::reading) fd.offset_ = offset;
        if (!reading && !writing) return;

        const auto sectors = fd.selectedTrack();
        std::uint32_t index{};
        if constexpr (!Archive::reading) {
            require(fd.transfer_ && !sectors.empty());
            index = std::uint32_t(fd.transfer_ - sectors.data());
        }
        ar(index);
        require(index < sectors.size() && offset < sectors[index].data.size());
        if constexpr (Archive::reading) fd.transfer_ = &sectors[index];
        if (writing) {
            require(!fd.drives_[fd.selectedDrive()].writeProtected);
            ar.blob(fd.writeBuffer_, 65'535);
            require(fd.writeBuffer_.size() == fd.transfer_->data.size());
        }
    }
};

Machine::Machine(const Machine& source, StateRestore, const FontRom& font, const Font16Rom* font16)
    : model_(source.model_), ipl_(source.ipl_), kanji_(source.kanji_),
      video_(font, clockHz, model_ == Model::turbo30, font16, kanji_.present() ? &kanji_ : nullptr) {}

std::vector<Byte> Machine::saveState() {
    require(programStarted_);
    Writer writer;
    StateCodec::transfer(writer, *this);
    return std::move(writer.data);
}

std::unique_ptr<Machine> Machine::restoreState(std::span<const Byte> state) const {
    return StateCodec::restore(*this, state);
}
}  // namespace x1
