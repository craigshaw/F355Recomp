// SPDX-License-Identifier: GPL-2.0-or-later
// Fixed USA console. Command decoding and V59 phase values follow the
// pinned Flycast hw/flashrom implementation (block layout from redream).
#pragma once
#include "boot.h"

namespace f355::boot {
class Firmware {
    enum class Phase : Word {
        idle, unlock, command, program, eraseUnlock, eraseCommand, erase, identify
    };
    Phase phase = Phase::idle;
    // The 2 MiB startup window contains only the live reset word and zeros.
    std::array<Byte, 2> stub{};
    static constexpr Word factory = partitions[0][0], user = partitions[2][0];
    static constexpr Word blockSize = 64, bitmap = flashBytes - blockSize;

    static std::uint16_t checksum(const Byte* block) {
        std::uint16_t crc = 0xffff;
        for (unsigned i = 0; i < blockSize - 2; ++i) {
            crc ^= std::uint16_t(block[i] << 8);
            for (unsigned bit = 0; bit < 8; ++bit)
                crc = std::uint16_t((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
        }
        return std::uint16_t(~crc);
    }

    // User records are appended in bitmap order. Older installations have
    // two copies of logical block 5. Only the latest valid one is live.
    Word settingsOffset() const {
        if (std::memcmp(flash.data() + user, "KATANA_FLASH____\x02", 17)) return 0;
        Word result = 0;
        for (Word pos = user + blockSize, bit = 0; pos < bitmap; pos += blockSize, ++bit) {
            if (flash[bitmap + bit / 8] & (0x80 >> (bit % 8))) break;
            const Byte* block = flash.data() + pos;
            if (block[0] == 5 && block[1] == 0 && checksum(block) == (block[62] | block[63] << 8))
                result = pos;
        }
        return result;
    }

    static bool protectedArea(Word address) { return (address & 0x1e000) == factory; }
    Byte readByte(Word address) {
        if (phase != Phase::identify) return flash[address & (flashBytes - 1)];
        phase = Phase::idle;
        switch (address & 0x43) {
        case 0: return 4;
        case 1: return 0xb0;
        case 2: return protectedArea(address);
        default: return 0;
        }
    }

public:
    std::array<Byte, flashBytes> flash{};

    // New offline console. Leave game history and network settings erased.
    void format(std::string_view ip) {
        if (ip.size() != ipBytes) throw std::runtime_error("Invalid USA bootstrap size");
        flash.fill(0xff);
        for (Word id : {2, 3, 4}) {
            auto header = flash.data() + partitions[id][0];
            std::memcpy(header, "KATANA_FLASH____", 16);
            header[16] = Byte(id);
            header[17] = 0;
        }
        constexpr char serial[] = "F355US";
        for (Word offset : {factory, factory + 0xa0}) {
            auto data = flash.data() + offset;
            std::memcpy(data, "00110Dreamcast  ", 16);
            Byte sum = 0;
            for (unsigned i = 0; i < 6; ++i) {
                data[0x58 + i] = serial[i];
                sum += data[0x58 + i];
            }
            data[0x56] = Byte(~sum);
            data[0x57] = sum;
            data[0x5f] = 0xfe;
        }
        auto firstRecord = [&](Word id, Word logical, const void* data, size_t size) {
            const auto base = partitions[id][0];
            auto block = flash.data() + base + blockSize;
            block[0] = Byte(logical);
            block[1] = Byte(logical >> 8);
            std::memcpy(block + 2, data, size);
            const auto crc = checksum(block);
            block[62] = Byte(crc);
            block[63] = Byte(crc >> 8);
            // One 64-byte bitmap for each group of up to 512 physical blocks.
            const auto length = partitions[id][1];
            const auto maps = (length / blockSize + 511) / 512;
            flash[base + length - maps * blockSize] = 0x7f;
        };
        // IP.BIN requires the formatted history marker before boot.
        firstRecord(4, 0x3fc, ip.data() + 0x6fc0, 13);
        // Logical block 5, fixed RTC, English, stereo.
        constexpr Byte settings[] = {0, 0, 0x5f, 0x90, 0, 1, 0, 1};
        firstRecord(2, 5, settings, sizeof(settings));
    }

    void reset(bool hard) {
        phase = Phase::idle;
        if (hard) {
            stub = {};
            flash.fill(0);
        }
    }

    // The launcher pins a formatted image including identity, factory
    // mirrors, USA region, English language and broadcast settings.
    void start(std::string_view seed, Word seconds) {
        if (seed.size() != flash.size()) throw std::runtime_error("Invalid F355 flash size");
        std::memcpy(flash.data(), seed.data(), flash.size());
        const Word pos = settingsOffset();
        if (!pos) throw std::runtime_error("Missing F355 console settings");
        Byte* block = flash.data() + pos;
        for (unsigned i = 0; i < 4; ++i) block[2 + i] = Byte(seconds >> (8 * i));
        const auto crc = checksum(block);
        block[62] = Byte(crc);
        block[63] = Byte(crc >> 8);
        phase = Phase::idle;
        stub = {Byte(trap), Byte(trap >> 8)};
    }

    const Byte* settings() const {
        const Word pos = settingsOffset();
        return pos ? flash.data() + pos + 2 : nullptr;
    }
    std::uint16_t resetWord() const { return resetOpcode(stub.data(), Word(stub.size())); }

    Word readRom(Word address, unsigned width) const {
        Word value = 0;
        for (unsigned i = 0; i < width; ++i) {
            const Word offset = (address + i) & 0x1fffff;
            if (offset < stub.size()) value |= Word(stub[offset]) << (8 * i);
        }
        return value;
    }
    Word readFlash(Word address, unsigned width) {
        Word value = 0;
        for (unsigned i = 0; i < width; ++i)
            value |= Word(readByte(address + i)) << (8 * i);
        return value;
    }

    void writeFlash(Word address, Word value, unsigned width) {
        if (width != 1) return;
        const Word offset = address & (flashBytes - 1);
        const Word low = offset & 0xffff, page = offset & 0xfff;
        const Byte data = Byte(value);
        const bool first = page == 0x555 || page == 0xaaa;
        const bool second = low == 0x2aa || low == 0x2aaa || page == 0x555;
        const auto previous = phase;
        phase = Phase::idle;
        switch (previous) {
        case Phase::idle:
        case Phase::eraseUnlock:
            if (first && data == 0xaa)
                phase = previous == Phase::idle ? Phase::unlock : Phase::eraseCommand;
            break;
        case Phase::unlock:
        case Phase::eraseCommand:
            if (second && data == 0x55)
                phase = previous == Phase::unlock ? Phase::command : Phase::erase;
            break;
        case Phase::command:
            if (low == 0x5555 && data == 0x90) phase = Phase::identify;
            if (low == 0x555 || low == 0x5555 || page == 0xaaa) {
                if (data == 0xa0) phase = Phase::program;
                if (data == 0x80) phase = Phase::eraseUnlock;
            }
            break;
        case Phase::program:
            if (!protectedArea(offset)) flash[offset] &= data;
            break;
        case Phase::erase:
            // Sector commands decode the first 8 KiB window of each base.
            for (const auto& sector : partitions) {
                if (sector[0] == factory) continue;
                if ((first && data == 0x10) || (data == 0x30 && (offset & 0x1e000) == sector[0]))
                    std::fill_n(flash.data() + sector[0], sector[1], Byte(0xff));
            }
            break;
        case Phase::identify:
            break;
        }
    }

    Word command() const { return Word(phase); }
    bool restoreCommand(Word value) {
        if (value > Word(Phase::identify)) return false;
        phase = Phase(value);
        return true;
    }
};
} // namespace f355::boot
