// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <filesystem>
#include <string>

namespace f355::app { struct Recording; }
namespace f355::quick {
void configure(const std::filesystem::path& slotBase, const std::string& identityBase,
               const std::filesystem::path& run, const char* check, app::Recording* capture);
void playback(const std::string& key, const std::filesystem::path& run, const app::Recording& source);
void request(bool load);
void waitForScanout();
void pump();
bool resumed();
void checkResult();
} // namespace f355::quick
