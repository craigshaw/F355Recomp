// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "installation.h"
#include "desktop.h"
#include "../input/controller.h"
#include "../input/wheel_preferences.h"
#include "../input/wheel_devices.h"
#include "../presentation/view.h"
#include <map>

namespace f355::app {
inline bool validName(const std::string& name) {
    if (name.empty() || name.size() > 48) return false;
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) continue;
        if (!i || (c != '_' && c != '-')) return false;
    }
    return true;
}

inline std::string token(std::string value) {
    require(validName(value), "Use 1-48 letters, digits, underscores or hyphens. Start with a letter or digit.");
    for (char& c : value) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return value;
}

inline bool bindable(int key) {
    return (key >= 'A' && key <= 'Z' && key != 'F') || (key >= '0' && key <= '9')
        || (key >= VK_LEFT && key <= VK_DOWN) || key == VK_SPACE || key == VK_RETURN
        || key == VK_SHIFT || key == VK_CONTROL || (key >= VK_NUMPAD0 && key <= VK_NUMPAD9);
}

struct Settings {
    std::string profile = "default";
    presentation::View view = presentation::View::wide;
    bool skip = false, playIntro = false, fullscreen = false, vsync = true;
    bool recordGameplay = false, showFPS = false, fitSuperwide = false;
    int scale = 1, volume = 100;
    input::Bindings bindings;
    wheel::Preferences steeringWheel;
    wheel::Selection wheelChoice;
    // Edits for other bases visited in this dialog share the atomic save.
    std::map<std::wstring,std::pair<bool,wheel::Preferences>> pendingWheels;

    void bind(size_t index, int key) {
        if (!bindable(key)) return;
        for (auto& old : bindings.keys)
            if (old == key) old = bindings.keys.at(index);
        bindings.keys.at(index) = key;
    }

    bool wide() const { return view != presentation::View::original; }
    bool superwide() const { return view == presentation::View::superwide; }

    std::wstring renderSize(int height) const {
        return std::to_wstring(presentation::renderWidth(view,height)) + L" \u00d7 " + std::to_wstring(height);
    }

    bool samePreferences(const Settings& other) const {
        return view == other.view && fullscreen == other.fullscreen && scale == other.scale
            && fitSuperwide == other.fitSuperwide && vsync == other.vsync && showFPS == other.showFPS
            && volume == other.volume && skip == other.skip && playIntro == other.playIntro
            && recordGameplay == other.recordGameplay
            && bindings.keys == other.bindings.keys && bindings.gamepad == other.bindings.gamepad
            && steeringWheel == other.steeringWheel && wheelChoice == other.wheelChoice
            && pendingWheels == other.pendingWheels;
    }

    Desktop desktop(bool checking) const {
        if (checking) return {};
        return {presentation::renderWidth(view, 720), 720, scale * 480, volume,
                fullscreen, vsync, showFPS, superwide() && fitSuperwide};
    }

    // Retained hardware host only. The offline build passes desktop() directly.
    std::string hostOptions() const {
        std::ostringstream cfg;
        cfg << "rend.Resolution = " << scale * 480
            << "\nrend.vsync = " << (vsync ? "yes" : "no")
            << "\naica.Volume = " << volume
            << "\n\n[window]\nfullscreen = " << (fullscreen ? "yes" : "no")
            << "\nwidth = " << (wide() ? 1280 : 960) << "\nheight = 720\n";
        return cfg.str();
    }

    // Only seed unsaved preferences from a manual DirectInput profile.
    // The DD1 test has its own starting gain. Neither path grants output.
    static int initialGain(const fs::path& profile, int fallback) {
        wchar_t trial[2]{};
        if (GetEnvironmentVariableW(L"F355_DD1_DRIVE",trial,2)==1 && trial[0]==L'1') return fallback;
        wchar_t text[128]{};
        GetPrivateProfileStringW(L"Wheel",L"Mode",L"",text,128,profile.c_str());
        if (_wcsicmp(text,L"Precision")) return fallback;
        GetPrivateProfileStringW(L"Wheel",L"ForceFeedback",L"",text,128,profile.c_str());
        if (std::wstring(text)!=L"DirectInput") return fallback;
        GetPrivateProfileStringW(L"Wheel",L"ForceGain",L"",text,128,profile.c_str());
        const int gain = wheel::percent(text,fallback);
        return gain ? gain : fallback;
    }

    static std::wstring wheelSection(const std::wstring& id) {
        if (id.empty()) return L"F355";
        require(wheel::validDeviceId(id),"Invalid wheel identity");
        return L"Wheel." + id;
    }

    void loadWheel(const fs::path& ini) {
        const auto section = wheelSection(wheelChoice.id);
        wchar_t text[16]{};
        auto value = [&](const wchar_t* key) {
            GetPrivateProfileStringW(section.c_str(),key,L"",text,16,ini.c_str());
            return std::wstring_view(text);
        };
        auto& w = steeringWheel;
        w.gain = wheel::percent(value(L"WheelGain"),w.gain);
        w.mix.road = wheel::percent(value(L"WheelRoad"),w.mix.road);
        w.mix.kerb = wheel::percent(value(L"WheelKerb"),w.mix.kerb);
        w.mix.impact = wheel::percent(value(L"WheelImpact"),w.mix.impact);
        w.mix.damping = wheel::percent(value(L"WheelDamping"),w.mix.damping);
        const auto overlay = value(L"ShowWheelOverlay");
        if (overlay==L"0" || overlay==L"1") w.overlay = overlay==L"1";
        if (!wheelChoice.id.empty()) {
            wchar_t rims[2048]{};
            GetPrivateProfileStringW(section.c_str(),L"RimProfiles",L"",rims,static_cast<DWORD>(std::size(rims)),ini.c_str());
            w.rims = wheel::Rims::decode(rims);
            wchar_t source[64]{};
            GetPrivateProfileStringW(section.c_str(),L"ButtonSource",L"",source,64,ini.c_str());
            w.sources.buttons=source;
            const auto flag = value(L"ForceFeedback");
            if (!flag.empty()) wheelChoice.feedback = flag==L"1";
            for (int i=0;i<3;++i) {
                GetPrivateProfileStringW(section.c_str(),wheel::sourceKeys[i],L"",source,64,ini.c_str());
                w.sources.axes[i]=wheel::AxisSource::decode(source);
                wchar_t axis[64]{};
                GetPrivateProfileStringW(section.c_str(),wheel::calibrationKeys[i],L"",axis,64,ini.c_str());
                w.calibration.axes[i] = wheel::decodeAxis(axis,i==0);
            }
        }
    }

    void selectWheel(const fs::path& ini, const wheel::Device& device) {
        require(device.usable && wheel::validDeviceId(device.id),"Cannot select this wheel");
        if (wheelChoice.id!=device.id) {
            // A matching legacy rig can inherit its existing mix once.
            // Never copy the gain or output permission to a different base.
            if (!wheelChoice.id.empty()) pendingWheels[wheelChoice.id] = {wheelChoice.feedback,steeringWheel};
            if (!device.legacy || !wheelChoice.id.empty()) steeringWheel = {};
            wheelChoice = {device.id,true,device.manualForce};
            const auto prior = pendingWheels.find(device.id);
            if (prior==pendingWheels.end()) loadWheel(ini);
            else {
                wheelChoice.feedback = prior->second.first;
                steeringWheel = prior->second.second;
                pendingWheels.erase(prior);
            }
        }
        wheelChoice.enabled = true;
    }

    static Settings load(const fs::path& ini, bool skipByDefault = false) {
        Settings s;
        s.skip = skipByDefault;
        auto& tuning = s.steeringWheel;
        tuning.gain = initialGain(ini.parent_path() / "wheel.ini",tuning.gain);
        if (!fs::exists(ini)) return s;
        auto number = [&](const wchar_t* key, int fallback, int low, int high) {
            int n = int(GetPrivateProfileIntW(L"F355", key, fallback, ini.c_str()));
            return low <= n && n <= high ? n : fallback;
        };
        wchar_t text[128]{};
        GetPrivateProfileStringW(L"F355", L"Profile", L"default", text, 128, ini.c_str());
        s.profile = token(fs::path(text).u8string());
        s.view = static_cast<presentation::View>(number(L"Widescreen", 1, 0, 2));
        s.skip = number(L"SkipLauncher", skipByDefault, 0, 1) != 0;
        s.playIntro = number(L"PlayIntro", 0, 0, 1) != 0;
        // Missing preferences in older installations must not enable capture.
        GetPrivateProfileStringW(L"F355", L"RecordGameplay", L"0", text, 128, ini.c_str());
        s.recordGameplay = std::wstring(text) == L"1";
        s.fullscreen = number(L"Fullscreen", 0, 0, 1) != 0;
        s.showFPS = number(L"ShowFPS", 0, 0, 1) != 0;
        s.vsync = number(L"VSync", 1, 0, 1) != 0;
        s.scale = number(L"RenderScale", 1, 1, 4);
        s.fitSuperwide = number(L"FitSuperwide", 0, 0, 1) != 0;
        s.volume = number(L"Volume", 100, 0, 100);
        GetPrivateProfileStringW(L"F355",L"WheelDevice",L"",text,128,ini.c_str());
        if (wheel::validDeviceId(text)) {
            tuning = {};
            s.wheelChoice.id = text;
            GetPrivateProfileStringW(L"F355",L"UseWheel",L"0",text,128,ini.c_str());
            s.wheelChoice.enabled = std::wstring_view(text)==L"1";
        }
        s.loadWheel(ini);
        auto& pad = s.bindings.gamepad;
        pad.slot = number(L"Gamepad", 0, 0, 4);
        pad.deadPercent = number(L"DeadZone", 10, 0, 40);
        pad.sensitivity = number(L"SteeringSensitivity", 50, 0, 100);
        pad.throttleDead = number(L"ThrottleDeadZone", 0, 0, 40);
        pad.brakeDead = number(L"BrakeDeadZone", 0, 0, 40);
        pad.rightStick = number(L"RightStick", 0, 0, 1) != 0;
        pad.swapTriggers = number(L"SwapTriggers", 0, 0, 1) != 0;
        auto buttons = pad.buttons;
        for (size_t i = 0; i < buttons.size(); ++i) {
            // Older profiles may use a bumper for a different action.
            if (i >= 6 && std::find(buttons.begin(),buttons.begin()+i,buttons[i]) != buttons.begin()+i) {
                buttons[i] = 0;
                while (std::find(buttons.begin(),buttons.begin()+i,buttons[i]) != buttons.begin()+i)
                    ++buttons[i];
            }
            buttons[i] = number((L"PadButton" + std::to_wstring(i)).c_str(), buttons[i], 0,
                                int(std::size(input::Gamepad::masks)) - 1);
            if (std::find(buttons.begin(), buttons.begin()+i, buttons[i]) != buttons.begin()+i)
                break; // A corrupt or partial swap must not double-bind a button.
            if (i + 1 == buttons.size()) pad.buttons = buttons;
        }
        auto keys = s.bindings.keys;
        for (size_t i = 0; i < keys.size(); ++i) {
            // Existing layouts may already use Space, Q or E. Give the new action
            // an unused key without discarding the driver's other bindings.
            if (i >= 13 && std::find(keys.begin(),keys.begin()+i,keys[i]) != keys.begin()+i) {
                keys[i] = 'A';
                while (!bindable(keys[i]) || std::find(keys.begin(),keys.begin()+i,keys[i]) != keys.begin()+i)
                    ++keys[i];
            }
            keys[i] = number((L"Key" + std::to_wstring(i)).c_str(), keys[i], 0, 255);
            if ((!bindable(keys[i]) && keys[i] != 'F') || std::find(keys.begin(), keys.begin() + i, keys[i]) != keys.begin() + i)
                return s; // Reject the whole mapping if two actions would share a key.
        }
        // F used to be the default brake. Move only the conflicting action.
        // Even if B is taken, 16 actions cannot occupy every other letter.
        auto legacy = std::find(keys.begin(), keys.end(), 'F');
        if (legacy != keys.end()) {
            int replacement = 'B';
            while (std::find(keys.begin(), keys.end(), replacement) != keys.end()) ++replacement;
            *legacy = replacement;
        }
        s.bindings.keys = keys;
        return s;
    }

    void save(const fs::path& ini) const {
        // Keep comments and unknown keys in existing installations. Publish
        // all the bindings together, including both sides of a key swap.
        wchar_t path[MAX_PATH]{};
        require(GetTempFileNameW(ini.parent_path().c_str(), L"f35", 0, path) != 0,
                "Cannot create temporary settings file");
        try {
            if (fs::exists(ini)) fs::copy_file(ini, path, fs::copy_options::overwrite_existing);
            auto put = [&](const std::wstring& key, const std::wstring& value) {
                require(WritePrivateProfileStringW(L"F355", key.c_str(), value.c_str(), path) != 0,
                        "Cannot write settings");
            };
            put(L"Profile", fs::path(token(profile)).wstring());
            put(L"Widescreen", std::to_wstring(static_cast<int>(view)));
            put(L"SkipLauncher", std::to_wstring(skip));
            put(L"PlayIntro", std::to_wstring(playIntro));
            put(L"RecordGameplay", std::to_wstring(recordGameplay));
            put(L"Fullscreen", std::to_wstring(fullscreen));
            put(L"ShowFPS", std::to_wstring(showFPS));
            put(L"VSync", std::to_wstring(vsync));
            put(L"RenderScale", std::to_wstring(scale));
            put(L"FitSuperwide", std::to_wstring(fitSuperwide));
            put(L"Volume", std::to_wstring(volume));
            auto writeWheel = [&](const std::wstring& id, bool feedback, const wheel::Preferences& w) {
                const auto section = wheelSection(id);
                auto number = [&](const wchar_t* key, int value) {
                    require(WritePrivateProfileStringW(section.c_str(),key,std::to_wstring(value).c_str(),path)!=0,
                            "Cannot save wheel preferences");
                };
                if (!id.empty()) {
                    number(L"ForceFeedback",feedback);
                    const auto rims=w.rims.encode();
                    require(WritePrivateProfileStringW(section.c_str(),L"RimProfiles",
                                                       rims.empty() ? nullptr : rims.c_str(),path)!=0,
                            "Cannot save wheel button profiles");
                    auto source=[&](const wchar_t* key,const std::wstring& text) {
                        require(WritePrivateProfileStringW(section.c_str(),key,text.empty() ? nullptr : text.c_str(),path)!=0,
                                "Cannot save wheel input source");
                    };
                    source(L"ButtonSource",w.sources.buttons);
                    for (int i=0;i<3;++i) {
                        source(wheel::sourceKeys[i],w.sources.axes[i].encode());
                        const auto axis = wheel::encodeAxis(w.calibration.axes[i]);
                        require(WritePrivateProfileStringW(section.c_str(),wheel::calibrationKeys[i],
                                                           axis.c_str(),path)!=0,"Cannot save wheel calibration");
                    }
                }
                number(L"WheelGain",w.gain);
                number(L"WheelRoad",w.mix.road);
                number(L"WheelKerb",w.mix.kerb);
                number(L"WheelImpact",w.mix.impact);
                number(L"WheelDamping",w.mix.damping);
                number(L"ShowWheelOverlay",w.overlay);
            };
            if (!wheelChoice.id.empty()) {
                put(L"WheelDevice",wheelChoice.id);
                put(L"UseWheel",std::to_wstring(wheelChoice.enabled));
            }
            for (const auto& [id,entry] : pendingWheels) writeWheel(id,entry.first,entry.second);
            writeWheel(wheelChoice.id,wheelChoice.feedback,steeringWheel);
            const auto& pad = bindings.gamepad;
            put(L"Gamepad", std::to_wstring(pad.slot));
            put(L"DeadZone", std::to_wstring(pad.deadPercent));
            put(L"SteeringSensitivity", std::to_wstring(pad.sensitivity));
            put(L"ThrottleDeadZone", std::to_wstring(pad.throttleDead));
            put(L"BrakeDeadZone", std::to_wstring(pad.brakeDead));
            put(L"RightStick", std::to_wstring(pad.rightStick));
            put(L"SwapTriggers", std::to_wstring(pad.swapTriggers));
            for (size_t i = 0; i < pad.buttons.size(); ++i)
                put(L"PadButton" + std::to_wstring(i), std::to_wstring(pad.buttons[i]));
            for (size_t i = 0; i < bindings.keys.size(); ++i)
                put(L"Key" + std::to_wstring(i), std::to_wstring(bindings.keys[i]));
            require(MoveFileExW(path, ini.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH),
                    "Cannot update settings.ini");
        } catch (...) {
            DeleteFileW(path);
            throw;
        }
    }
};

enum class Startup { launcher, play, check, replay };
inline Startup startup(int argc, const char* arg, bool skip, bool shift) {
    if (argc == 1) return skip && !shift ? Startup::play : Startup::launcher;
    if ((argc == 4 && std::string(arg) == "--replay")
        || (argc == 3 && std::string(arg) == "--replay-stop")) return Startup::replay;
    if (argc == 7 && std::string(arg) == "--check-reference") return Startup::check;
    if ((argc == 7 || argc == 8) && (std::string(arg) == "--check" || std::string(arg) == "--check-camera"))
        return Startup::check;
    if (argc == 2 && std::string(arg) == "--play") return Startup::play;
    if (argc == 2 && std::string(arg) == "--launcher") return Startup::launcher;
    throw std::runtime_error("Use F355.exe, F355.exe --play or F355.exe --launcher");
}

inline bool needsImport(const fs::path& home) {
#ifdef F355_MACHINE
    return !fs::exists(home / "game") && fs::is_directory(locations().install / "setup");
#else
    return false;
#endif
}

bool launch(const fs::path& home, Settings& settings);
enum class LauncherResult { cancel, play, saveAndResume, exitToDesktop };
LauncherResult editSettings(HWND owner, Settings& preferences);
} // namespace f355::app
