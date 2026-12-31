// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "storage.h"

namespace f355::app {
inline constexpr char indexHash[] = "7c47c68617342e6d5589352cf6313acdedbd9304187214768136952165442acd";

// Validate the exact bytes that will supply filenames and sector ranges.
inline std::string checkedIndex(const fs::path& index) {
    require(fs::is_regular_file(index), "Missing file F355.files");
    const auto size = fs::file_size(index);
    require(size <= 128*1024, "Invalid F355 file index size.");
    auto data = read(index, size);
    require(digest(data) == indexHash, "Expected the original USA F355 file index.");
    return data;
}

template<class Visit>
void forEachGameFile(const std::string& checked, Visit visit) {
    std::istringstream in(checked);
    std::string header, name, expected;
    std::getline(in, header);
    unsigned sector, size, count = 0;
    while (in >> sector >> size >> expected >> name) {
        visit(sector, size, expected, name);
        ++count;
    }
    require(in.eof() && count == 467, "Incomplete F355 game installation");
}

inline void verify(const fs::path& index) {
    forEachGameFile(checkedIndex(index), [&](unsigned, unsigned size, const auto& expected, const auto& name) {
        auto path = index.parent_path() / name;
        require(fs::is_regular_file(path) && fs::file_size(path) == size && fileDigest(path) == expected,
                "Missing or damaged game file " + name);
    });
}

inline std::string checkedProgram(const fs::path& game) {
    std::string program;
    forEachGameFile(checkedIndex(game / "F355.files"), [&](unsigned, unsigned size,
                    const auto& expected, const auto& name) {
        if (name != "1ST_READ.BIN") return;
        program = read(game / name, size);
        require(digest(program) == expected, "Check the installed game files.");
    });
    require(!program.empty(), "Missing USA program");
    return program;
}

// Pin complete sets. A card from another generation is never a valid substitute.
struct SeedHashes { const char *flash, *first, *second; };
inline constexpr SeedHashes installedV1 {
    "3d8ac5702b11c285d7754ba29b7054cf60671a7215715296846196a55a15cc98",
    "421be7c240e464917aac5f428824c4204a71ce2352b90db170d9653bb61ced57",
    "b4c5a531493665876fc72c3fcdef8ebd05fe0f7d14fb2aa73dd87d3586670b20"
};
inline constexpr SeedHashes generatedV2 {
    "604eb0248e14ce137965d5bf4f4c52f07f4cb3973f0f6a9a0aed5a06785ffbb5",
    "db0ce3c5fd8190e56b1c4c5eb11c76004b6f106367110e9137a5e037125d4f92",
    "02b9c3471c5f3066a8a1fdf036344a998d899d44a33bb4457b23a1d44cf9f29e"
};

inline const SeedHashes& seedVersion(const std::string& flash) {
    const auto hash = digest(flash);
    if (hash == generatedV2.flash) return generatedV2;
    require(hash == installedV1.flash, "Wrong console flash seed");
    return installedV1;
}

struct Seeds {
    std::string flash;
    std::unique_ptr<Pair> cards;
};

inline Seeds checkedSeeds(const fs::path& seed) {
    Seeds result{read(seed / "console-flash.bin", 131072), loadCards(seed)};
    const auto& expected = seedVersion(result.flash);
    require(digest((*result.cards)[0]) == expected.first && digest((*result.cards)[1]) == expected.second,
            "Wrong initial F355 cards");
    return result;
}

inline void verifyInstallation(const fs::path& home) {
    verify(home / "game/F355.files");
    checkedSeeds(home / "game/system");
}

inline bool validInstallation(const fs::path& home) {
    try {
        verifyInstallation(home);
        return true;
    } catch (const std::runtime_error&) {
        return false;
    }
}

// A direct start can share an existing import without assuming that the
// launcher started this process. Only an explicit data path enables Easy Setup.
struct Locations {
    fs::path install;
    fs::path home;
    bool managed;
};

inline Locations resolveLocations(const fs::path& install, const fs::path& data) {
    if (!data.empty()) {
        require(data.is_absolute(), "RECOMPLAUNCHER_DATA must be an absolute path.");
        return {install, data, true};
    }
    const auto shared = install / "recompdata";
    if (fs::is_regular_file(shared / "game/F355.files") && validInstallation(shared))
        return {install, shared, false};
    return {install, install, false};
}

// Resolve once, before the session changes its working directory.
inline const Locations& locations() {
    static const Locations paths = [] {
        const auto install = executable().parent_path();
#ifdef F355_MACHINE
        std::wstring data(32768, 0);
        auto count = GetEnvironmentVariableW(L"RECOMPLAUNCHER_DATA", data.data(), DWORD(data.size()));
        require(count < data.size(), "RECOMPLAUNCHER_DATA is too long.");
        data.resize(count);
        return resolveLocations(install, data);
#else
        return Locations{install, install, false};
#endif
    }();
    return paths;
}
} // namespace f355::app
