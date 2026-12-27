// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <filesystem>

struct PolyParam;

namespace f355::graphics {
bool loadCockpitTextures(const std::filesystem::path& directory);
void clearCockpitTextures();
bool bindCockpitTextures(PolyParam* draws);
}
