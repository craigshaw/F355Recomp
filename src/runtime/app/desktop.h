// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <filesystem>
#include <stdexcept>
#include <string>

namespace f355::app {
// Logical window dimensions follow the driving view. Changing render
// scale alone must leave a manually sized window alone.
struct Desktop {
    int width = 640, height = 480, resolution = 480, volume = 100;
    bool fullscreen = false, vsync = true, showFPS = false, fitSuperwide = false;
};
struct SessionPaths {
    std::filesystem::path index, data, run;

    std::filesystem::path shaderCache(const std::string& name) const {
        if (name != "dx11_shader_cache.bin" && name != "dx11oit_shader_cache.bin")
            throw std::runtime_error("Unexpected F355 shader cache name");
        return data / name;
    }
};
struct Settings;
// Automated runs have no player preferences or interactive shortcuts.
void runDesktop(const Desktop& options, const SessionPaths& paths, const Settings* player);
} // namespace f355::app
