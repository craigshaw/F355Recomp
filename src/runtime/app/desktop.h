// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <filesystem>
#include <stdexcept>
#include <string>

namespace f355::app {
// Passed once, before SDL or any device worker starts. Automated runs
// always use the same presentation profile, regardless of settings.ini.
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
void runDesktop(const Desktop& options, const SessionPaths& paths, bool checking);
} // namespace f355::app
