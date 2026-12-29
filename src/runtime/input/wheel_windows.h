// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "controller.h"
#include "wheel_command.h"
#include "force_output.h"
#include "wheel_preferences.h"
#include "wheel_devices.h"
#include <filesystem>
#include <optional>

namespace f355::wheel {
Devices discover(const std::filesystem::path& ini);
const Device& activeDevice();
void configure(const std::filesystem::path& ini, const Preferences& preferences, const Selection& selection);
void readPreferences(Preferences& preferences, Selection& selection);
void applyPreferences(const Preferences& preferences, bool enable);
void setDriving(bool player);
void toggleOverlay();
void start(void* window, const std::filesystem::path& run);
void beginShutdown();
void stop();
void reset();
bool inputReady(std::optional<force::Mix>& mix);
bool hasForceBackend();
void publishForce(force::Signal signal, const std::optional<force::Mix>& mix);
void stopFeedback(bool fault = false);
void suspendFeedback(bool settings = false);
void resumeFeedback();
const char* notice(int& durationMs);
input::State read();
} // namespace f355::wheel
