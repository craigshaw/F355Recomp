// SPDX-License-Identifier: GPL-2.0-or-later
#include "import.h"
#include "image.h"
#include "defaults.h"

namespace f355::media {
namespace {
namespace fs = std::filesystem;
using app::require;

// An interrupted import can never be mistaken for an installed game.
// Only remove the temporary directory this invocation actually created.
struct Staging {
    fs::path path;
    explicit Staging(const fs::path& home) {
        uint64_t id;
        require(BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&id), sizeof(id),
                BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0, "Cannot name the import folder.");
        path = home / ("game-import-" + std::to_string(id));
        require(fs::create_directory(path), "Cannot create the import folder.");
    }
    ~Staging() {
        if (!path.empty()) {
            std::error_code ec;
            fs::remove_all(path,ec);
        }
    }
    void publish(const fs::path& destination, bool repair = false) {
        defaults::create(path);
        // Only managed setup can replace a damaged import. Never recursively
        // delete an existing folder which may contain files we didn't create.
        fs::path backup;
        if (repair) {
            backup = destination.parent_path() / "cache" / path.filename();
            require(fs::is_directory(destination) && MoveFileW(destination.c_str(), backup.c_str()),
                    "Cannot set aside the damaged game folder. Close any programs using it.");
        }
        if (!MoveFileW(path.c_str(),destination.c_str())) {
            if (repair && !MoveFileW(backup.c_str(), destination.c_str()))
                throw std::runtime_error("Cannot restore the original game folder. It is at " + backup.u8string());
            throw std::runtime_error("Cannot install the game. Check the destination folder.");
        }
        path.clear();
    }
};

void checkCancel(const Progress& progress) {
    require(!progress.cancel, "Disc import cancelled.");
}
} // namespace

// Developer installation from native_files.py. Only names from the verified
// index are copied, and both paths publish a complete new game directory.
void installFiles(const fs::path& home, const fs::path& source) {
    const auto game = home / "game";
    require(!fs::exists(game), "A game folder already exists. No files were changed.");
    const auto index = app::checkedIndex(source / "F355.files");
    Staging staging(home);
    app::write(staging.path / "F355.files", index);
    app::forEachGameFile(index, [&](unsigned, unsigned size, const auto&, const auto& name) {
        require(fs::is_regular_file(source / name) && fs::file_size(source / name) == size,
                "Missing or damaged game file " + name);
        fs::copy_file(source / name, staging.path / name);
    });
    app::verify(staging.path / "F355.files");
    staging.publish(game);
}

void importImage(const fs::path& home, const fs::path& source, Action action, Progress& progress,
                 const fs::path& setup) {
    const bool install = action == Action::install || action == Action::repair;
    const bool identify = action == Action::identify;
    const auto game = home / "game";
    const auto package = action == Action::check ? game : (setup.empty() ? home / "setup" : setup);
    checkCancel(progress);
    if (install || identify) {
        require(action == Action::repair || !fs::exists(game), "A game folder already exists. No files were changed.");
        require(fs::space(home).available >= 250ull*1024*1024, "Free 250 MiB for the game files.");
    }
    const auto index = app::checkedIndex(package / "F355.files");
    auto image = openImage(source);
    std::unique_ptr<Staging> staging;
    if (install) {
        staging = std::make_unique<Staging>(home);
        app::write(staging->path / "F355.files",index);
    }

    // Only the pinned index supplies destination names and file extents.
    unsigned count = 0;
    app::forEachGameFile(index,[&](unsigned fad, unsigned size, const auto& expected, const auto& name) {
        checkCancel(progress);
        // Identify the release before confirmation without unpacking it. Reopen
        // and verify everything on Install, even if the source path is unchanged.
        if (identify && name != "IP.BIN" && name != "ISO.ROOT" && name != "1ST_READ.BIN") return;
        const auto blocks = (size+2047)/2048;
        std::string data(blocks*2048,'\0');
        image->read(fad-45150,blocks,data.data());
        if (data.find_first_not_of('\0',size) != std::string::npos)
            throw InvalidImage("Unexpected sector padding in " + name);
        data.resize(size);
        if (app::digest(data) != expected) {
            if (name == "IP.BIN" && data.compare(0,15,"SEGA SEGAKATANA") == 0
                    && data.substr(48,8).find('U') == std::string::npos)
                throw WrongRelease("This disc is for another region. Choose the US Dreamcast release of F355 Challenge (MK-0100).");
            if (name == "IP.BIN" || name == "ISO.ROOT")
                throw WrongRelease("Use the original USA disc (MK-0100). Modified or rebuilt discs are incompatible.");
            throw InvalidImage("Damaged or incompatible USA disc data in " + name);
        }
        if (install) {
            app::write(staging->path / name,data);
            progress.copied = count + 1;
        }
        ++count;
        const unsigned percent = identify ? count * 100 / 3 : count * (install ? 95 : 100) / 467;
        if (progress.report && percent < 100 && percent / 5 != progress.percent / 5)
            progress.report(percent);
        progress.percent = percent;
    });
    checkCancel(progress);
    if (identify) require(count == 3, "Missing US disc identification files.");
    if (install) {
        app::verify(staging->path / "F355.files");
        checkCancel(progress);
        staging->publish(game, action == Action::repair);
        progress.percent = 100;
    }
}
} // namespace f355::media
