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
    bool published = false;
    bool unavailable = false;
};

// These files reserve a driver name together. Only the card pair is required.
inline std::array<fs::path,4> driverFiles(const fs::path& saves, const std::string& name) {
    const auto key = token(name);
    return {saves / ("quick-" + key + ".f355state"),
            saves / ("quick-" + key + ".32x9.f355state"),
            saves / ("player-" + key + ".previous"),
            saves / ("player-" + key + ".sav")};
}

inline DriverProfile readDriver(const fs::path& home, const std::string& key) {
    DriverProfile result;
    const auto path = driverFiles(home / "saves", key).back();
    try {
        if (!fs::exists(path)) return result;
        result.published = true;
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
    const auto files = driverFiles(saves, key);
    require(key != "default" && key != active &&
            std::none_of(files.begin(), files.end(), [](const auto& path) { return fs::exists(path); }),
            "That profile name is already in use. Choose another name.");
    auto cards = checkedSeeds(home / "game/system").cards;
    auto player = playerData(home / "game");
    player.put((*cards)[0], driver);
    const auto check = player.read(inspect((*cards)[0]).player);
    require(check.name == driver.name && check.country == driver.country, "Cannot verify the new driver.");
    fs::create_directories(saves);
    publish(files.back(), encode(*cards), false);
    return key;
}

inline std::string driverAfterDelete(const std::vector<std::string>& drivers,
                                     const std::string& active, const std::string& key) {
    if (key != active) return active;
    if (key != "default" && std::find(drivers.begin(), drivers.end(), "default") != drivers.end())
        return "default";
    for (const auto& other : drivers)
        if (other != key) return other;
    return "default";
}

// Windows removes each file when its handle closes. Keep the handles open
// so a failed deletion or settings update can cancel all pending removals.
inline void deleteDriver(const fs::path& home, const std::string& key,
                         const std::string& next, Settings& saved) {
    struct PendingFile : Handle {
        PendingFile() : Handle(INVALID_HANDLE_VALUE) {}
        bool mark(BOOLEAN remove) const {
            FILE_DISPOSITION_INFO info{remove};
            return SetFileInformationByHandle(value, FileDispositionInfo, &info, sizeof(info)) != 0;
        }
    };
    const auto files = driverFiles(home / "saves", key);
    std::array<PendingFile, files.size()> pending;
    for (size_t i = 0; i < files.size(); ++i) {
        pending[i].value = CreateFileW(files[i].c_str(), DELETE, 0, nullptr, OPEN_EXISTING,
                                       FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (pending[i].value != INVALID_HANDLE_VALUE) continue;
        if (GetLastError() == ERROR_FILE_NOT_FOUND && i + 1 < files.size()) continue;
        throw std::runtime_error("Cannot open " + files[i].filename().u8string() + " for deletion.");
    }

    size_t marked = 0;
    try {
        for (; marked < pending.size(); ++marked) {
            const auto& file = pending[marked];
            if (file.value != INVALID_HANDLE_VALUE && !file.mark(TRUE))
                throw std::runtime_error("Cannot delete " + files[marked].filename().u8string() + ".");
        }
        if (next != saved.profile) {
            auto updated = saved;
            updated.profile = next;
            updated.save(home / "settings.ini");
            saved = std::move(updated);
        }
    } catch (...) {
        bool cancelled = true;
        while (marked) {
            const auto& file = pending[--marked];
            if (file.value != INVALID_HANDLE_VALUE && !file.mark(FALSE)) cancelled = false;
        }
        require(cancelled, "Could not cancel all deletions. Check the files in saves.");
        throw;
    }
}
} // namespace f355::app
