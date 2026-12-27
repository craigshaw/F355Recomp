// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "car_settings.h"
#include "driver_name.h"
#include "installation.h"
#include "settings.h"

namespace f355::app {
inline PlayerData playerData(const fs::path& game) {
    return PlayerData(checkedProgram(game).substr(0x1571cc, 64));
}

// A view of the published cards. Only A1 supplies the startup identity.
struct DriverProfile {
    struct Preset { unsigned card; CarSetup setup; };
    DriverName driver;
    std::vector<Preset> presets;
    bool unavailable = false;
};

inline DriverProfile readDriver(const fs::path& home, const std::string& key) {
    DriverProfile result;
    auto path = home / "saves" / ("player-" + token(key) + ".sav");
    try {
        if (!fs::exists(path)) return result;
        auto cards = std::make_unique<Pair>();
        decode(read(path, 40 + sizeof(Pair)), *cards);
        for (unsigned i = 0; i < cards->size(); ++i) {
            const auto dir = inspect((*cards)[i]);
            if (!i) result.driver = playerData(home / "game").read(dir.player);
            if (dir.populated())
                for (const auto& setup : car_settings::read(dir.system))
                    if (setup.number) result.presets.push_back({i + 1, setup});
        }
    } catch (const std::exception&) {
        // The player can still switch profiles or verify the installation.
        result.unavailable = true;
    }
    return result;
}

// Never use another driver's data as the starting point. The key is stable
// even when Save Game later changes the display name on A1.
inline std::string createDriver(const fs::path& home, const DriverName& driver, const std::string& active) {
    require(!driver.name.empty() && DriverName::supported(driver.name), "Use 1 to 12 letters or digits.");
    const auto key = token(driver.name);
    const auto saves = home / "saves";
    const auto path = saves / ("player-" + key + ".sav");
    require(key != "default" && key != active && !fs::exists(path) &&
            !fs::exists(saves / ("player-" + key + ".previous")) &&
            !fs::exists(saves / ("quick-" + key + ".f355state")) &&
            !fs::exists(saves / ("quick-" + key + ".32x9.f355state")),
            "That profile name is already in use. Choose another name.");
    auto cards = checkedSeeds(home / "game/system").cards;
    auto player = playerData(home / "game");
    player.put((*cards)[0], driver);
    const auto check = player.read(inspect((*cards)[0]).player);
    require(check.name == driver.name && check.country == driver.country, "Cannot verify the new driver.");
    fs::create_directories(saves);
    publish(path, encode(*cards), false);
    return key;
}
} // namespace f355::app
