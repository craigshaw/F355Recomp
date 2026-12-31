// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <filesystem>

namespace f355::media {
enum class Action { identify, check, install, repair };
struct Progress {
    std::atomic<unsigned> percent{0};
    std::atomic<unsigned> copied{0};
    std::atomic<bool> cancel{false};
    void (*report)(unsigned) = nullptr;
};
void importImage(const std::filesystem::path& home, const std::filesystem::path& source,
                 Action action, Progress& progress, const std::filesystem::path& setup = {});
void installFiles(const std::filesystem::path& home, const std::filesystem::path& source);
} // namespace f355::media
