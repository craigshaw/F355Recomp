// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller.h"
#include "wheel_command.h"
#include <filesystem>

namespace f355::wheel {
void configure(const std::filesystem::path& ini);
void start(void* window, const std::filesystem::path& run);
void stop();
void reset();
bool inputReady();
const char* notice();
input::State read();
} // namespace f355::wheel
