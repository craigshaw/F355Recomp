// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace f355::files {

// FAD is the guest's sector number including the 150-sector lead-in.
// Each extent is a real loose file. The importer verifies zero tail padding.
class Reader {
    static constexpr std::uint32_t sector = 2048;
    struct Extent {
        std::uint32_t first, end, bytes;
        std::filesystem::path path;
        std::ifstream stream;
    };
    std::vector<Extent> extents;

public:
    explicit Reader(const std::filesystem::path& index) {
        std::ifstream input(index);
        std::string line;
        if (!std::getline(input, line) || line != "F355-USA-1")
            throw std::runtime_error("Missing or invalid F355 file index");
        // The launcher checks the index and all file hashes once before boot.
        while (std::getline(input, line)) {
            std::istringstream row(line);
            std::uint32_t first, bytes;
            std::string hash, name, extra;
            if (!(row >> first >> bytes >> hash >> name) || (row >> extra)
                || hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos
                || name.find_first_not_of("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz_.-") != std::string::npos
                || name.front() == '.' || name.back() == '.' || bytes == 0
                || first < 45150 || first >= 549300 || bytes > (549300 - first) * sector
                || (!extents.empty() && first < extents.back().end))
                throw std::runtime_error("Invalid F355 file extent");
            auto path = index.parent_path() / name;
            if (!std::filesystem::is_regular_file(path) || std::filesystem::file_size(path) != bytes)
                throw std::runtime_error("Missing or truncated F355 file " + name);
            extents.push_back({first, first + (bytes + sector - 1) / sector, bytes, path, {}});
        }
        if (extents.empty() || !input.eof()) throw std::runtime_error("Incomplete F355 file index");
    }

    // Stage the entire request before exposing any bytes to the guest. A
    // gap, short read or unsupported range is fatal, never an implicit zero.
    void read(std::uint32_t fad, std::uint32_t count, std::uint8_t* destination) {
        if (count == 0) return;
        if (!destination || fad >= 549300 || count > 549300 - fad)
            throw std::runtime_error("Invalid F355 file range");
        auto it = std::lower_bound(extents.begin(), extents.end(), fad,
            [](const Extent& e, std::uint32_t value) { return e.end <= value; });
        const auto first = fad;
        buffer.resize(size_t(count) * sector);
        while (count) {
            if (it == extents.end() || fad < it->first)
                throw std::runtime_error("Unmapped F355 sector " + std::to_string(fad));
            const auto n = std::min(count, it->end - fad);
            const auto offset = (fad - it->first) * sector;
            const auto bytes = std::min(n * sector, it->bytes - offset);
            auto* out = buffer.data() + (fad - first) * sector;
            auto& stream = it->stream;
            if (!stream.is_open()) stream.open(it->path, std::ios::binary);
            if (!stream.seekg(offset) || !stream.read(reinterpret_cast<char*>(out), bytes))
                throw std::runtime_error("F355 read failed at sector " + std::to_string(fad));
            std::memset(out + bytes, 0, n * sector - bytes);
            fad += n;
            count -= n;
            ++it;
        }
        std::memcpy(destination, buffer.data(), buffer.size());
    }

private:
    std::vector<std::uint8_t> buffer;
};
} // namespace f355::files
