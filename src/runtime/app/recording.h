// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "storage.h"
#include "../input/replay.h"
#include <json.hpp>
#include <string_view>

namespace f355::app {
using Json = nlohmann::json;

// One atomic file. SHA-256 covers the version, one JSON line, an exact
// F355VM01 starting profile, optional sealed snapshot and F355MN02 plan.
struct Recording {
    Json info;
    std::string initial, plan, snapshot;

    static constexpr size_t profileBytes = 40 + sizeof(Pair);
    static constexpr size_t maxHeader = 4096;
    static constexpr size_t maxSnapshot = 64 * 1024 * 1024;
    static constexpr size_t maxBytes = maxHeader + profileBytes + 12 + 24 * input::maxFrames + 32 + maxSnapshot;

    unsigned frames() const {
        const auto& n = info.at("frames");
        require(n.is_number_unsigned() && (n > 0 || info.contains("stop"))
                && n <= input::maxFrames, "Invalid recording duration");
        return n.get<unsigned>();
    }

    void startPlayback(std::uint64_t origin) const {
        input::liveReplay.start(true, origin);
        if (info.contains("views"))
            info.at("views").get_to(input::liveReplay.views);
    }

    void validate() const {
        const auto limit = frames() + unsigned(!snapshot.empty());
        if (info.contains("views")) {
            const auto& changes = info.at("views");
            require(changes.is_array(), "Invalid recording views");
            std::uint64_t previous = 0;
            for (const auto& change : changes) {
                require(change.is_array() && change.size() == 2 && change[0].is_number_unsigned()
                        && change[0] > previous && change[0] <= frames() && change[1].is_number_unsigned()
                        && change[1] <= unsigned(presentation::View::superwide), "Invalid recording view change");
                previous = change[0].get<std::uint64_t>();
            }
        }
        require(!info.contains("stop") || info.at("stop").is_object(), "Invalid recording stop");
        require(snapshot.size() <= maxSnapshot && (snapshot.empty() == !info.contains("snapshot_bytes")),
                "Inconsistent recording origin");
        if (!snapshot.empty())
            require(info.at("snapshot_bytes").is_number_unsigned()
                    && info.at("snapshot_bytes") == snapshot.size()
                    && info.at("profile").is_string(), "Invalid recording snapshot");
        require(initial.size() == profileBytes, "Missing initial profile");
        std::string_view bytes(plan);
        const auto version = input::readActions(
            [&](void* dest, size_t n) {
                if (bytes.size() < n) return false;
                std::memcpy(dest, bytes.data(), n);
                bytes.remove_prefix(n);
                return true;
            },
            [limit](unsigned frame, unsigned, unsigned flags, auto...) {
                if (frame > limit || flags) throw std::runtime_error("Invalid recording action");
            });
        require(version == 2 && bytes.empty(), "Invalid recording plan");
    }

    std::string pack() const {
        validate();
        auto bytes = (snapshot.empty() ? "F355RC01" : "F355RC02") + info.dump() + "\n";
        require(bytes.size() <= maxHeader, "Recording header too large");
        bytes.reserve(bytes.size() + initial.size() + snapshot.size() + plan.size() + 32);
        bytes += initial;
        bytes += snapshot;
        bytes += plan;
        Hash hash;
        hash.add(bytes.data(), bytes.size());
        bytes += hash.finish();
        return bytes;
    }

    static Recording load(const fs::path& path) {
        const auto size = fs::file_size(path);
        require(size > profileBytes + 40 && size <= maxBytes, "Invalid recording size");
        auto bytes = read(path, size_t(size));
        Hash hash;
        hash.add(bytes.data(), bytes.size()-32);
        const bool resumed = bytes.compare(0, 8, "F355RC02") == 0;
        require((resumed || bytes.compare(0, 8, "F355RC01") == 0)
                && bytes.compare(bytes.size()-32, 32, hash.finish()) == 0,
                "Unrecognized or damaged recording");
        const auto end = bytes.find('\n');
        require(end < maxHeader && end + 1 + profileBytes < bytes.size()-32, "Invalid recording header");
        bytes.resize(bytes.size()-32);
        auto header = Json::parse(bytes.substr(8, end-8));
        const size_t begin = end + 1 + profileBytes;
        size_t n = 0;
        if (resumed) {
            require(header.at("snapshot_bytes").is_number_unsigned(), "Missing recording snapshot");
            n = header.at("snapshot_bytes").get<size_t>();
            require(n && n <= maxSnapshot && n < bytes.size() - begin, "Invalid recording snapshot size");
        }
        Recording result{std::move(header), bytes.substr(end+1, profileBytes),
                         bytes.substr(begin+n), bytes.substr(begin, n)};
        result.validate();
        return result;
    }

    void publish(const fs::path& directory) const {
        auto data = pack();
        fs::create_directories(directory);
        replace(directory / "latest.f355rec", data);
        auto best = directory / "longest.f355rec";
        if (!fs::exists(best) || frames() >= load(best).frames())
            replace(best, data);
    }
};
} // namespace f355::app
