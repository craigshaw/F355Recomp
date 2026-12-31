// SPDX-License-Identifier: GPL-2.0-or-later
#include "settings.h"
#include "installation.h"
#ifdef F355_MACHINE
#include "../media/import.h"
#include "../media/image.h"
#include "../maple/transport.h"
#include "../presentation/opening.h"
#include "../input/wheel_windows.h"
#endif
#include "recording.h"
#include "quick.h"
#include "../presentation/offline_menu.h"
#include "../presentation/view.h"
#include "../presentation/wide_menu.h"
#include <nowide/cstdlib.hpp>
#include <chrono>
#include <iomanip>

#ifndef F355_NATIVE_DEVICES
int runHardware(int argc, char** argv, std::string index, bool test, bool showFPS);
#endif

namespace f355::app {
constexpr char rtcSeed[] = "0x905f0000";
constexpr char sourceDisc[] = "c12c97d60cb6f34f24ad457353b4ca6ce7a0e897ea1bf91aeb6cb0ee22689c05";
#ifndef F355_NATIVE_DEVICES
constexpr char config[] = R"([config]
Dynarec.Enabled = no
UseReios = yes
Dreamcast.Region = 1
Dreamcast.Broadcast = 0
Dreamcast.Cable = 3
Dreamcast.Language = 1
Dreamcast.AutoLoadState = no
Dreamcast.AutoSaveState = no
pvr.rend = 2
rend.ThreadedRendering = yes
rend.ShowFPS = no
rend.WideScreen = no
rend.SuperWideScreen = no
rend.ScreenStretching = 100
FetchBoxart = no
Debug.GDBEnabled = no
Sh4Clock = 200
)";
constexpr char logging[] = R"(
[input]
RawInput = no

[log]
LogToFile = yes
LogToConsole = no
Verbosity = 3
)";

#endif
#ifdef F355_MACHINE
// F355 is a Windows GUI executable. Use the inherited pipe directly, even
// when there is no console and the CRT's stdout isn't open.
static void setupLine(std::string text) {
    for (char& c : text) if (c == '\r' || c == '\n') c = ' ';
    text += '\n';
    DWORD written;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), text.data(), DWORD(text.size()), &written, nullptr);
}

static void prepareGame(int argc, char** argv) {
    const auto& paths = locations();
    const auto setup = paths.install / "setup";
    require(argc == 2 || (argc == 3 && std::string(argv[2]).rfind("--disc=", 0) == 0),
            "Expected --prepare with an optional --disc=path argument.");
    setupLine("progress 0 Checking F355 game files");
    checkedIndex(setup / "F355.files");
    const bool exists = fs::exists(paths.home / "game");
    const bool ready = exists && validInstallation(paths.home);
    if (argc == 2) {
        require(ready, "Game data is missing or damaged. Choose your USA disc again in Easy Setup.");
    } else {
        // A replacement selection must pass every disc check, even when an
        // existing install is good. Only one release can match the pinned index.
        media::Progress progress;
        progress.report = [](unsigned percent) {
            setupLine("progress 0." + std::string(percent < 10 ? "0" : "") +
                      std::to_string(percent) + " Reading USA disc");
        };
        const auto action = ready ? media::Action::check :
                            exists ? media::Action::repair : media::Action::install;
        media::importImage(paths.home, fs::u8path(argv[2] + 7), action, progress, setup);
    }
    setupLine(ready ? "progress 1 Already built" : "progress 1 Game files verified");
}
#endif

std::string timestamp() {
    SYSTEMTIME t{};
    GetSystemTime(&t);
    char text[40];
    std::snprintf(text, sizeof(text), "%04u-%02u-%02uT%02u:%02u:%02u.%03uZ",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    return text;
}

Json report(const fs::path& path) {
    std::ifstream in(path);
    require(bool(in), "Missing completion report " + path.filename().u8string());
    return Json::parse(in);
}

void record(const fs::path& path, const Json& data) {
    write(path, data.dump(2, ' ', false, Json::error_handler_t::replace) + "\n");
}

void env(const char* key, const std::string& value) {
    require(nowide::setenv(key, value.c_str(), 1) == 0, "Cannot initialize game environment");
}

struct Session {
    const fs::path exe = executable(), home = locations().home, index = home / "game/F355.files";
    fs::path run, runtime, plan, profile;
    std::string name, previous, flashHash;
    Settings settings;
    bool test = false, playback = false, captureCheck = false;
    Recording recording;
    unsigned frames = 0;
    Json initial = Json::array();

    bool options(int argc, char** argv);
    void prepare();
    void finish();
    void completeRecording();
    Json recordingCards() const;
    void publishRecording(const Json& final);
    void verifyReplay(const Json& final) const;
};

Json files(const Directory& dir) {
    Json result = Json::object();
    auto info = [](const File& f) {
        return Json{{"description", f.description}, {"payload_sha256", digest(f.payload)}};
    };
    if (dir.populated()) {
        result["F355DATA.PLY"] = info(dir.player);
        result["F355DATA.SYS"] = info(dir.system);
    }
    for (const auto& lap : dir.laps) result[lap.first] = info(lap.second);
    return result;
}

std::string snapshotKey(const std::string& name) {
    return name + "|" + indexHash + "|" + F355_KERNEL_SHA256;
}

bool Session::options(int argc, char** argv) {
    using presentation::View;
    const auto ini = home / "settings.ini";
    if (argc <= 2) settings = Settings::load(ini, locations().managed);
    const auto mode = startup(argc, argv[1], settings.skip, argc == 1 && (GetAsyncKeyState(VK_SHIFT) & 0x8000));
    playback = mode == Startup::replay;
    test = playback || mode == Startup::check;
    if (!test) {
        if ((mode == Startup::launcher || needsImport(home)) && !launch(home, settings)) return false;
        if (!fs::exists(ini)) settings.save(ini);
#ifdef F355_MACHINE
        wheel::configure(home / "wheel.ini", settings.steeringWheel, settings.wheelChoice);
        if (wheel::live) settings.recordGameplay = false; // pad recordings lack wheel identity
#endif
        input::configureWindows(settings.bindings);
        if (settings.recordGameplay) input::liveReplay.start(false, 0, settings.view);
        name = settings.profile;
        run = home / "cache/last";
        runtime = home / "cache/host";
        profile = home / "saves" / ("player-" + name + ".sav");
    } else {
        // Test plans and profiles never share a directory with player saves.
        auto base = home / "checks";
        run = base / ("run-" + token(argv[playback ? argc-1 : 2]));
        runtime = run / "host";
        if (playback) {
            if (argc == 3) {
                const auto dir = home / "cache/last-stop";
                const auto details = report(dir / "report.json");
                const auto path = dir / "stop.f355rec";
                require(details.value("recording_sha256", "") == fileDigest(path), "No matching stop recording");
                recording = Recording::load(path);
                require(recording.info.at("stop") == details.at("execution").at("stop"), "Wrong stop recording");
            } else {
                recording = Recording::load(home / "recordings" / (token(argv[2]) + ".f355rec"));
            }
            const auto& info = recording.info;
            require(info.at("file_index_sha256") == indexHash && info.at("rtc_seed") == rtcSeed,
                    "Incompatible recording");
            frames = recording.frames();
            settings.view = info.at("wide").get<bool>() ? View::wide : View::original;
            if (info.value("superwide", false)) {
                require(settings.wide(), "Invalid recording aspect");
                settings.view = View::superwide;
            }
            presentation::localMenus = info.value("local_menus", false);
#ifdef F355_MACHINE
            if (recording.snapshot.empty()) {
                // The first fast-start build always skipped at logo entry.
                presentation::skipFrame = info.value("skip_frame", info.value("fast_start", false) ? 1u : 0u);
            }
#endif
            plan = run / "input-plan.bin";
            require(fs::create_directories(run), "Choose a fresh replay name");
            write(plan, recording.plan);
            if (recording.snapshot.empty()) recording.startPlayback(0);
            else {
                input::liveReplay.start(true); // Delay view changes until the snapshot loads.
                auto driver = token(info.at("profile").get<std::string>());
                quick::playback(snapshotKey(driver), run, recording);
            }
            return true;
        }
        const bool camera = std::string(argv[1]) == "--check-camera";
        presentation::localMenus = std::string(argv[1]) == "--check";
        std::string route = argv[3];
#ifdef F355_MACHINE
        if (presentation::localMenus && (route.rfind("skip@", 0) == 0 || route.rfind("intro@", 0) == 0)) {
            settings.playIntro = route.rfind("intro@", 0) == 0;
            const auto frame = route.substr(route.find('@') + 1);
            require(!frame.empty() && frame.find_first_not_of("0123456789") == std::string::npos,
                    "Expected skip@frame or intro@frame");
            presentation::testPress = std::stoul(frame);
            require((presentation::testPress || settings.playIntro) && presentation::testPress < 1800,
                    "Invalid skip frame");
            route = "-";
        }
#endif
        if (route != "-") plan = base / (token(route) + ".bin");
        size_t n = 0;
        frames = std::stoul(argv[4], &n);
        require(n == std::strlen(argv[4]) && frames && frames <= input::maxFrames, "Invalid check length");
        if (std::string(argv[5]) != "-") {
            name = token(argv[5]);
            profile = base / "saves" / ("player-" + name + ".sav");
        }
        const std::string aspect = argv[6];
        require(aspect == "wide" || aspect == "original" || aspect == "superwide", "Invalid aspect");
        settings.view = aspect == "superwide" ? View::superwide : aspect == "wide" ? View::wide : View::original;
        if (camera) {
            require(profile.empty() && !plan.empty(), "Camera checks require a plan and no profile");
            presentation::cameraCheckHeight = 720;
            if (argc == 8) {
                std::string height = argv[7];
                if (height.rfind("fit", 0) == 0) {
                    settings.fitSuperwide = true;
                    height.erase(0, 3);
                }
                require(settings.superwide() && (height == "960" || height == "1440"),
                        "Expected 960, 1440, fit960 or fit1440 for a superwide check");
                presentation::cameraCheckHeight = std::stoi(height);
            }
        }
        require(fs::create_directory(run), "Choose a fresh check name");
    }
#ifdef F355_MACHINE
    // This first wheel profile has no compatible pad quick-state layout.
    if (!test && wheel::live) return true;
#endif
    if (!test || (argc == 8 && !presentation::cameraCheckHeight)) {
        require(!profile.empty(), "A quick slot requires a profile");
        std::string action = test ? argv[7] : "";
        captureCheck = test && action.rfind("record@", 0) == 0;
        if (captureCheck) action.replace(0, 6, "load");
        quick::configure(profile.parent_path() / ("quick-" + name),
            snapshotKey(name), run, test ? action.c_str() : nullptr,
            (captureCheck || (!test && settings.recordGameplay)) ? &recording : nullptr);
    }
    return true;
}

void Session::prepare() {
#ifdef F355_MACHINE
    presentation::interactiveOpening = !test;
    presentation::playIntro = settings.playIntro;
#endif
    presentation::appliedView = presentation::requestedView = settings.view;
    presentation::lockWideMenu = settings.wide() && (playback
        ? recording.info.value("wide_menu_locked", false) : presentation::localMenus);
    verify(index);
    auto seedsOnDisk = checkedSeeds(home / "game/system");
    auto& images = seedsOnDisk.cards;
    flashHash = digest(seedsOnDisk.flash);
    require(!playback || recording.info.at("flash_seed_sha256") == flashHash, "Incompatible recording");
    if (!test) {
        // Rotate only files owned by the runtime. Never empty a directory supplied by the player.
        fs::create_directories(run);
        for (const auto* file : {"static-report.json", "save-report.json", "save-events.csv",
                "input-report.json", "file-report.json", "recording.json", "menu-events.jsonl", "flycast.log", "metrics.json",
                "virtual-force.csv", "force-commands.csv", "wheel-exit.txt",
                "cards/MK-0100_vmu_save_A1.bin", "cards/vmu_save_A2.bin"})
            fs::remove(run / file);
        fs::remove(run / "cards");
    }
    fs::create_directories(runtime / "data");
    fs::current_path(run);
#ifndef F355_NATIVE_DEVICES
    write(runtime / "emu.cfg", std::string(config) + (test ? "" : settings.hostOptions()) + logging);
#endif
    write(runtime / "data/dc_nvmem.bin", seedsOnDisk.flash);
    if (!profile.empty()) {
        fs::create_directories(profile.parent_path());
        if (fs::exists(profile)) {
            previous = read(profile, 40 + sizeof(Pair));
            decode(previous, *images);
        }
    }
    if (playback) decode(recording.initial, *images);
    if (!test && settings.recordGameplay)
        recording.initial = previous.empty() ? encode(*images) : previous;
    Json seeds = Json::array(), meta = Json::array();
    for (unsigned i = 0; i < 2; ++i) {
        const auto& image = (*images)[i];
        auto dir = inspect(image);
        require(i || dir.populated(), "Expected an initialized A1 card");
        meta.push_back(files(dir));
        initial.push_back(digest(image));
        seeds.push_back({{"name", names[i]}, {"sha256", initial[i]}});
        write(runtime / "data" / names[i], std::string((const char*)image.data(), image.size()));
    }
    const bool audit = test && !playback;
#ifdef F355_MACHINE
    // Experimental Maple layouts are only for cold, fully scripted checks
    // on disposable card seeds. Never select one for play or a saved profile.
    if (!audit || plan.empty() || !profile.empty()) nowide::unsetenv("F355_WHEEL_PROBE");
    else if (const char* probe = nowide::getenv("F355_WHEEL_PROBE")) {
        if (std::string(probe) == "wheel-fine") wheel::mode = wheel::Mode::precision;
    }
#endif
    if (test) {
        if (!name.empty())
            record(run / "profile.json", {{"name", name}, {"initial", initial}, {"files", meta},
                {"revision", previous.empty() ? Json(nullptr) : Json(digest(previous))}});
        record(run / "run.json", {{"pid", GetCurrentProcessId()}, {"launched_utc", timestamp()},
            {"executable_sha256", fileDigest(exe)}, {"static_source_sha256", F355_KERNEL_SHA256},
            {"profile_name", name}, {"runtime", runtime.u8string()}, {"initial_vmus", seeds},
            {"frame_limit", frames}, {"game_widescreen", settings.wide()}, {"rtc_seed", rtcSeed},
            {"camera_check", presentation::cameraCheckHeight != 0},
            {"camera_check_height", presentation::cameraCheckHeight},
            {"camera_check_fit", settings.fitSuperwide},
            {"superwide_probe", settings.superwide()},
            {"local_menus", presentation::localMenus}, {"wide_menu_locked", presentation::lockWideMenu},
            {"menu_plan_sha256", plan.empty() ? "" : fileDigest(plan)}, {"flash_seed_sha256", flashHash},
            {"disc_sha256", indexHash}, {"file_index_sha256", indexHash}, {"source_disc_sha256", sourceDisc},
            {"input_mode", "native"}, {"file_mode", "native"}, {"save_mode", "native"},
            {"input_audit", audit}, {"file_audit", audit}, {"save_audit", true}});
    }
    for (const auto* key : {"F355_TRACE_DIR", "F355_COVERAGE_DIR", "F355_REGION_PLAN",
                            "F355_ORACLE_SUITE", "F355_ALLOW_INTRO", "F355_AUDIO_DIAGNOSTICS"})
        nowide::unsetenv(key);
    env("F355_RUNTIME_DIR", runtime.u8string());
    env("F355_RUN_DIR", run.u8string());
    env("F355_FILE_INDEX", index.u8string());
    for (const auto* key : {"F355_INPUT_MODE", "F355_FILE_MODE", "F355_SAVE_MODE"}) env(key, "native");
    env("F355_INPUT_AUDIT", audit ? "1" : "0");
    env("F355_FILE_AUDIT", audit ? "1" : "0");
    env("F355_SAVE_AUDIT", "1");
    env("F355_STATIC_MODE", "host");
    env("F355_STATIC_POLICY", "strict");
    env("F355_STATIC_START", "0xac008300");
    env("F355_STATIC_FAST", "on");
    env("F355_STATIC_AUDIT", audit ? "1" : "0");
    env("F355_STATIC_DISPATCH", "graph");
    env("F355_STATIC_LIMIT", audit ? "200000000000" : "0");
    env("F355_AOT_MODE", "off");
    env("F355_RTC_SEED", rtcSeed);
    // A resumed replay sets its exact end after the restore succeeds.
    const auto budget = playback && !recording.snapshot.empty() ? 600u
        : frames + unsigned(playback && recording.info.contains("stop"));
    env("F355_MAX_FRAMES", std::to_string(budget));
    env("F355_MENU_PLAN", plan.u8string());
    env("F355_MENU_HANDOFF", "0");
    env("F355_RECORD_INPUT", "0");
    env("F355_GAME_WIDESCREEN", settings.wide() ? "1" : "0");
}

Json Session::recordingCards() const {
    if (recording.snapshot.empty()) return initial;
    auto pair = std::make_unique<Pair>();
    decode(recording.initial, *pair);
    return Json::array({digest((*pair)[0]), digest((*pair)[1])});
}

void Session::completeRecording() {
    const auto& capture = input::liveReplay;
    require(!capture.failed(), "Recording capacity exceeded or input timeline incomplete");
    recording.plan = capture.plan();
    const bool wide = capture.initialView != presentation::View::original;
    recording.info = {{"utc", timestamp()}, {"frames", capture.frames()}, {"wide", wide},
        {"local_menus", presentation::localMenus}, {"wide_menu_locked", wide && presentation::localMenus},
        {"fingerprint", capture.fingerprint()}, {"file_index_sha256", indexHash},
        {"flash_seed_sha256", flashHash}, {"rtc_seed", rtcSeed}, {"kernel_sha256", F355_KERNEL_SHA256},
        {"executable_sha256", fileDigest(exe)}};
    if (capture.initialView == presentation::View::superwide) recording.info["superwide"] = true;
#ifdef F355_MACHINE
    if (recording.snapshot.empty() && presentation::skipFrame) recording.info["skip_frame"] = presentation::skipFrame;
#endif
    if (!capture.views.empty()) recording.info["views"] = capture.views;
    if (!recording.snapshot.empty()) {
        recording.info["profile"] = name;
        recording.info["snapshot_bytes"] = recording.snapshot.size();
    }
}

// Called only after the profile transaction has succeeded. A full disk or
// unwritable recordings folder must not turn a successful save into a failure.
void Session::publishRecording(const Json& final) {
    try {
        if (report(run / "input-report.json").at("live_polls") == 0 || !input::liveReplay.frames()) {
            record(run / "recording.json", {{"status", "before-handoff"}});
            return;
        }
        completeRecording();
        recording.info["final_cards"] = final;
        recording.publish(home / "recordings");
        record(run / "recording.json", {{"status", "saved"}, {"recording", recording.info},
            {"input_plan_sha256", digest(recording.plan)}, {"initial_cards", recordingCards()}});
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Recording error: %s\n", e.what());
        try { record(run / "recording.json", {{"status", "error"}, {"message", e.what()}}); }
        catch (const std::exception&) {} // Even cache/last may be full.
    }
}

void Session::verifyReplay(const Json& final) const {
    const auto& capture = input::liveReplay;
    const auto& info = recording.info;
    auto inputReport = report(run / "input-report.json");
    const bool match = !capture.failed() && capture.frames() == frames
        && inputReport.at("live_polls") == 0 && inputReport.at("host_polls") == 0
        && info.at("fingerprint") == capture.fingerprint() && info.at("final_cards") == final;
    record(run / "replay-result.json", {{"match", match}, {"recorded", info},
        {"frames", capture.frames()}, {"fingerprint", capture.fingerprint()}, {"final_cards", final}});
    require(match, "Playback ended early or diverged. See replay-result.json.");
}

void Session::finish() {
    auto cpu = report(run / "static-report.json");
    if (playback && recording.info.contains("stop")) {
        const auto& capture = input::liveReplay;
        const auto inputs = report(run / "input-report.json");
        const bool match = !capture.failed() && capture.frames() == frames
            && cpu.at("armed") == true && cpu.at("policy") == "strict"
            && cpu.at("stop").is_object() && cpu.at("stop") == recording.info.at("stop")
            && inputs.at("live_polls") == 0 && inputs.at("host_polls") == 0
            && recording.info.at("fingerprint") == capture.fingerprint();
        record(run / "replay-result.json", {{"match", match}, {"frames", capture.frames()},
            {"stop", cpu.at("stop")}, {"fingerprint", capture.fingerprint()}});
        require(match, "Stop replay diverged. See replay-result.json.");
        return;
    }
    if (!cpu.at("stop").is_null()) {
        std::ostringstream text;
        text.imbue(std::locale::classic());
        text << "Uncovered game code at 0x" << std::hex << cpu.at("stop").at("pc").get<unsigned>()
             << ". The previous save is unchanged.";
        if (!test) {
            try {
                // Always keep the stop report. Only opt-in sessions supply
                // replay inputs and a copy of the starting cards.
                auto dir = home / "cache/last-stop";
                fs::create_directories(dir);
                const auto data = settings.recordGameplay ? input::liveReplay.plan() : std::string{};
                Json details{{"schema", 1}, {"utc", timestamp()}, {"execution", cpu},
                    {"kernel_sha256", F355_KERNEL_SHA256}, {"executable_sha256", fileDigest(exe)},
                    {"profile", name}, {"initial_cards", recordingCards()},
                    {"wide", presentation::appliedView != presentation::View::original},
                    {"superwide", presentation::appliedView == presentation::View::superwide},
                    {"resumed", quick::resumed()},
                    {"profile_sha256", previous.empty() ? "" : digest(previous)},
                    {"recording_enabled", settings.recordGameplay},
                    {"initial_profile_sha256", settings.recordGameplay ? digest(recording.initial) : ""},
                    {"input_plan_sha256", data.empty() ? "" : digest(data)}};
                for (const auto* file : {"metrics.json", "input-report.json", "file-report.json", "save-report.json"})
                    if (fs::is_regular_file(run / file)) details[file] = report(run / file);
                // A failed write must not associate an older reproduction
                // with this stop, or prevent publishing the CPU report.
                if (settings.recordGameplay) {
                    try {
                        replace(dir / "input-plan.bin", data);
                        replace(dir / "initial.sav", recording.initial);
                    } catch (const std::exception& e) {
                        details["input_error"] = e.what();
                    }
                }
                if (!data.empty() && !input::liveReplay.failed()) {
                    try {
                        completeRecording();
                        recording.info["stop"] = cpu.at("stop");
                        auto bytes = recording.pack();
                        replace(dir / "stop.f355rec", bytes);
                        details["recording_sha256"] = digest(bytes);
                    } catch (const std::exception& e) {
                        details["recording_error"] = e.what();
                    }
                }
                replace(dir / "report.json", details.dump(2) + "\n");
                text << "\nDiagnostic files saved in cache/last-stop.";
            } catch (const std::exception& e) {
                text << "\nCould not save diagnostics: " << e.what();
            }
        }
        throw std::runtime_error(text.str());
    }
    require(cpu.at("mode") == "host" && cpu.at("armed") == true && cpu.at("complete") == true
            && cpu.at("native").get<uint64_t>() && cpu.at("policy") == "strict"
            && cpu.at("stale") == 0 && cpu.at("declined") == 0, "Incomplete native execution");
    auto status = report(run / "save-report.json");
    require(status.at("mode") == "native" && status.at("host_calls") == 0 && status.at("idle") == true,
            "Incomplete card transaction");
    auto cards = loadCards(run / "cards");
    auto a = inspect((*cards)[0]), b = inspect((*cards)[1]);
    require(a.populated(), "Missing F355 save files");
    Transactions transactions[] = {Transactions(a), Transactions(b)};
    auto calls = readTransactions(run / "save-events.csv", transactions);
    require((calls || quick::resumed()) && status.at("calls") == calls, "Incomplete save audit");
    Json final = Json::array();
    for (unsigned i = 0; i < 2; ++i) {
        final.push_back(digest((*cards)[i]));
#ifdef F355_MACHINE
        if (i == 1 && test && !playback && profile.empty() && !plan.empty()
                && !maple::hasSecondCard(maple::wheelProbe())) {
            require(initial[i] == final[i] && !transactions[i].reads && !transactions[i].phases
                    && status.at("reads").at(i) == 0 && status.at("writes").at(i) == 0
                    && status.at("blocks").at(i) == 0, "Unexpected access to detached A2");
            continue;
        }
#endif
        require(transactions[i].complete(status.at("reads").at(i), status.at("writes").at(i),
                status.at("blocks").at(i), quick::resumed()) && (initial[i] == final[i] || transactions[i].phases > 0),
                "Unfinished save. The previous profile is unchanged.");
    }
    if (playback) {
        verifyReplay(final);
        return;
    }
    if (profile.empty()) return;
    auto data = encode(*cards);
    require(previous.empty() ? !fs::exists(profile) : read(profile, previous.size()) == previous,
            "Another program changed this profile");
    if (data != previous) {
        if (!previous.empty()) {
            auto backup = profile;
            replace(backup.replace_extension(".previous"), previous);
        }
        replace(profile, data);
    }
    if (!test) {
        if (settings.recordGameplay) publishRecording(final);
    } else {
        if (captureCheck) {
            completeRecording();
            recording.info["final_cards"] = final;
            replace(run / "resume.f355rec", recording.pack());
        }
        record(run / "profile-result.json", {{"revision", digest(data)}, {"cards", final},
                {"files", Json::array({files(a), files(b)})}, {"changed", final != initial}});
    }
}
} // namespace f355::app

extern "C" int SDL_main(int argc, char** argv) {
    using namespace f355::app;
    const bool preparing = argc >= 2 && std::string(argv[1]) == "--prepare";
    try {
        Session game;
#ifdef F355_MACHINE
        if (preparing) require(locations().managed, "Easy Setup requires RECOMPLAUNCHER_DATA.");
        if (argc == 3 && std::string(argv[1]) == "--install-files") {
            f355::media::installFiles(game.home, fs::u8path(argv[2]));
            return 0;
        }
#endif
        fs::create_directories(game.home / "cache");
        Handle lock(CreateFileW((game.home / "cache/session.lock").c_str(), GENERIC_WRITE, 0, nullptr,
                               OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        require(lock.value != INVALID_HANDLE_VALUE, "F355 is already running or this folder is read-only.");
#ifdef F355_MACHINE
        if (preparing) {
            try {
                prepareGame(argc, argv);
            } catch (const f355::media::InvalidImage& e) {
                setupLine(std::string("wrong-input game ") + e.what());
                return 1;
            }
            return 0;
        }
#endif
        if (!game.options(argc, argv)) return 0;
        game.prepare();
#ifdef F355_NATIVE_DEVICES
        auto desktop = game.settings.desktop(game.test);
        if (f355::presentation::cameraCheckHeight > 720) {
            desktop.resolution = f355::presentation::cameraCheckHeight;
            desktop.fitSuperwide = game.settings.fitSuperwide;
            desktop.fullscreen = desktop.fitSuperwide;
        }
        runDesktop(desktop, {game.index, game.runtime / "data", game.run}, game.test ? nullptr : &game.settings);
#else
        require(runHardware(argc, argv, game.index.u8string(), game.test, game.settings.showFPS) == 0,
                "Game host failed");
#endif
        f355::quick::checkResult();
        game.finish();
        if (game.test)
            record(game.run / "process-exit.json", {{"exit_code", 0}, {"ended_utc", timestamp()}});
        return 0;
    } catch (const std::exception& e) {
#ifdef F355_MACHINE
        if (preparing) {
            setupLine(std::string("F355 setup failed. ") + e.what());
            return 1;
        }
#endif
        if (argc <= 2) MessageBoxA(nullptr, e.what(), "F355 Challenge", MB_ICONERROR | MB_OK);
        else std::fprintf(stderr, "F355 error: %s\n", e.what());
        return 1;
    }
}
