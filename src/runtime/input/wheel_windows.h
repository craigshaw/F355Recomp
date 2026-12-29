// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller.h"
#include "wheel_command.h"
#include "force_output.h"
#include "virtual_force.h"
#include <filesystem>
#include <optional>

namespace f355::wheel {
void configure(const std::filesystem::path& ini);
void start(void* window, const std::filesystem::path& run);
void beginShutdown();
void stop();
void reset();
bool inputReady(std::optional<force::Mix>& mix);
bool forceEnabled();
void publishForce(force::Signal signal, const std::optional<force::Mix>& mix);
void disarm(bool emergency = false);
void toggleForce();
void adjustForce(bool fine, int delta);
void forceFunctionKey();
const char* notice(int& durationMs);
input::State read();
} // namespace f355::wheel
