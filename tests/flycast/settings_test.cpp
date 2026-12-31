// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../../src/runtime/app/driver_profile.h"

using namespace f355::app;

static void check(bool condition) {
    require(condition, "Launcher settings test failed");
}

static void driverDeletion(const fs::path& home) {
    const auto ini = home / "settings.ini";
    const auto saves = home / "saves";
    check(fs::create_directory(saves));
    Settings prefs;
    prefs.profile = "test";
    prefs.save(ini);
    const auto files = driverFiles(saves, "test");
    for (const auto& file : files) write(file, file.filename().u8string());
    write(saves / "player-test2.sav", "other");
    write(saves / "player-default.sav", "default");
    const std::vector<std::string> drivers{"default", "test", "test2"};
    check(driverAfterDelete(drivers,"test","test") == "default");
    check(driverAfterDelete(drivers,"test","default") == "test");
    check(driverAfterDelete(drivers,"default","default") == "test");
    check(driverAfterDelete({"test"},"test","test") == "default");
    check(driverAfterDelete({"default"},"default","default") == "default");

    // A locked save prevents deletion. A locked INI fails later, when all
    // four files are marked for deletion but their handles are still open.
    for (const auto& blocked : {files.front(), files.back(), ini}) {
        Handle lock(CreateFileW(blocked.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        check(lock.value != INVALID_HANDLE_VALUE);
        bool failed = false;
        try { deleteDriver(home, "test", "default", prefs); }
        catch (const std::runtime_error&) { failed = true; }
        check(failed && prefs.profile == "test" && Settings::load(ini).profile == "test");
        for (const auto& file : files)
            check(read(file,file.filename().u8string().size()) == file.filename().u8string());
    }
    deleteDriver(home, "test", "default", prefs);
    check(prefs.profile == "default" && Settings::load(ini).profile == "default");
    for (const auto& file : files) check(!fs::exists(file));
    const auto before = fileDigest(ini);
    write(saves / "player-test.sav", "new");
    deleteDriver(home, "test", "default", prefs);
    check(!fs::exists(saves / "player-test.sav") && !fs::exists(saves / "deleted"));
    check(fileDigest(ini) == before && read(saves / "player-test2.sav", 5) == "other");
    check(read(saves / "player-default.sav", 7) == "default");
    fs::remove(saves / "player-test2.sav");
    fs::remove(saves / "player-default.sav");
    check(fs::remove(saves));
    fs::remove(ini);
}

int main() {
    using f355::presentation::View;
    using f355::presentation::fittedSuperwideHeight;
    using f355::presentation::renderWidth;
    check(fittedSuperwideHeight(960, 1920, 1080) == 540);
    check(renderWidth(View::superwide, 540) == 1920);
    check(fittedSuperwideHeight(1440, 5120, 1440) == 1440);
    check(fittedSuperwideHeight(960, 5120, 1440) == 960);
    check(fittedSuperwideHeight(1440, 3840, 900) == 900);
    check(fittedSuperwideHeight(960, 1792, 504) == 504);
    check(fittedSuperwideHeight(960, 1366, 768) == 384);
    check(fittedSuperwideHeight(480, 1920, 1080) == 480);
    check(fittedSuperwideHeight(960, 0, 0) == 960);
    check(startup(1, nullptr, false, false) == Startup::launcher);
    check(startup(1, nullptr, true, false) == Startup::play);
    check(startup(1, nullptr, true, true) == Startup::launcher);
    check(startup(2, "--launcher", true, false) == Startup::launcher);
    check(startup(2, "--play", false, true) == Startup::play);
    check(startup(7, "--check", true, true) == Startup::check);
    check(startup(7, "--check-reference", true, true) == Startup::check);
    check(startup(7, "--check-camera", true, true) == Startup::check);
    check(startup(8, "--check-camera", true, true) == Startup::check);
    check(startup(8, "--check", true, true) == Startup::check);
    check(!bindable('F') && !bindable(VK_F5) && !bindable(VK_F10) && !bindable(VK_F11) && !bindable(VK_F12));
    check(startup(4, "--replay", true, true) == Startup::replay);
    check(startup(3, "--replay-stop", true, true) == Startup::replay);
    check(token("Test_2-3") == "test_2-3");
    check(!validName("../save") && !validName("") && !validName("-test") && !validName(std::string(49,'a')));
    const auto dir = fs::current_path() / ("settings-test-" + std::to_string(GetCurrentProcessId()));
    check(fs::create_directory(dir));
    driverDeletion(dir);
    // A newly created driver cannot replace either a save or an in-progress write.
    const auto profile = dir / "player-test.sav";
    const auto temp = dir / "player-test.sav.tmp";
    auto refuse = [&] {
        try { publish(profile, "new", false); }
        catch (const std::runtime_error&) { return; }
        check(false);
    };
    write(temp, "pending");
    refuse();
    check(!fs::exists(profile) && read(temp,7) == "pending");
    fs::remove(temp);
    publish(profile, "first", false);
    refuse();
    check(!fs::exists(temp) && read(profile,5) == "first");
    replace(profile, "second");
    check(read(profile,6) == "second");
    fs::remove(profile);
    const auto ini = dir / "settings.ini";
    {
        const auto standalone = resolveLocations(dir, {});
        check(!standalone.managed && standalone.home == dir);
        const auto shared = dir / "recompdata";
        check(!fs::exists(shared));
        check(fs::create_directory(shared));
        check(resolveLocations(dir, {}).home == dir);
        check(fs::create_directory(shared / "game"));
        const auto index = shared / "game/F355.files";
        write(index, "invalid");
        check(resolveLocations(dir, {}).home == dir);
        const auto managed = resolveLocations(dir, shared);
        check(managed.managed && managed.install == dir && managed.home == shared);
        check(fs::remove(index) && fs::remove(shared / "game") && fs::remove(shared));
        bool rejected = false;
        try { resolveLocations(dir, "relative"); }
        catch (const std::runtime_error&) { rejected = true; }
        check(rejected);

        check(Settings::load(ini, true).skip);
        write(ini, "[F355]\nVolume=37\n");
        auto prefs = Settings::load(ini, true);
        check(prefs.skip && prefs.volume == 37 && prefs.vsync && !prefs.playIntro);
        check(startup(1,nullptr,prefs.skip,false) == Startup::play);
        check(startup(1,nullptr,prefs.skip,true) == Startup::launcher);
        write(ini, "[F355]\nProfile=alex\nSkipLauncher=0\nWidescreen=2\nFitSuperwide=1\n"
                   "RenderScale=4\nFullscreen=1\nPlayIntro=1\nVSync=0\nShowFPS=1\nVolume=33\n"
                   "[Wheel.other]\nWheelGain=8\n");
        prefs = Settings::load(ini, true);
        check(!prefs.skip && prefs.profile == "alex" && prefs.superwide() && prefs.fitSuperwide &&
              prefs.scale == 4 && prefs.fullscreen && prefs.playIntro && !prefs.vsync && prefs.showFPS &&
              prefs.volume == 33);
        prefs.save(ini);
        check(Settings::load(ini, true).samePreferences(prefs));
        check(GetPrivateProfileIntW(L"Wheel.other", L"WheelGain", 0, ini.c_str()) == 8);
        fs::remove(ini);
    }
    auto s = Settings::load(ini);
    check(s.steeringWheel == f355::wheel::Preferences{5,{50,50,50,20},true});
    const auto hardware = dir / "wheel.ini";
    write(hardware, "[Wheel]\r\nMode=Precision\r\nForceFeedback=Off\r\nForceGain=70\r\n");
    check(Settings::load(ini).steeringWheel.gain == 5);
    write(hardware, "[Wheel]\r\nMode=Precision\r\nForceFeedback=DirectInput\r\nForceGain=18\r\nForceDirection=Normal\r\n");
    check(Settings::load(ini).steeringWheel.gain == 18);
    check(!s.showFPS && !s.fitSuperwide && s.desktop(false).width == 1280);
    SessionPaths paths{dir / "game/F355.files", dir / "host/data", dir};
    check(paths.shaderCache("dx11_shader_cache.bin") == paths.data / "dx11_shader_cache.bin");
    for (const auto* invalid : {"", "..", "../settings.ini", "C:/elsewhere", "emu.cfg"}) {
        bool rejected = false;
        try { paths.shaderCache(invalid); }
        catch (const std::runtime_error&) { rejected = true; }
        check(rejected);
    }
    check(s.bindings.sample([](int k) { return k == 'B'; }).brake);
    check(!s.bindings.sample([](int k) { return k == 'F'; }).brake);
    check(!fs::exists(ini) && !s.skip && !s.recordGameplay && s.view == View::wide && s.bindings.gamepad.threshold() == 3277);
    write(ini, "[F355]\r\nWidescreen=1\r\n");
    check(Settings::load(ini).view == View::wide);
    write(ini, "[F355]\r\nProfile=Driver_2\r\nWidescreen=0\r\nOther=kept\r\n");
    s = Settings::load(ini);
    check(s.profile == "driver_2" && !s.playIntro && !s.recordGameplay && !s.wide() && s.vsync && !s.fullscreen && s.volume == 100);
    s.skip = s.playIntro = s.fullscreen = s.recordGameplay = s.showFPS = true;
    s.bind(12, 'F');
    check(s.bindings.keys[12] == 'B');
    s.vsync = false;
    s.scale = 3;
    s.volume = 65;
    s.steeringWheel = {85,{60,85,50,40},false};
    auto& pad = s.bindings.gamepad;
    pad.deadPercent = 25;
    pad.slot = 3;
    pad.sensitivity = 74;
    pad.throttleDead = 9;
    pad.brakeDead = 11;
    pad.rightStick = pad.swapTriggers = true;
    pad.bind(0,1);
    pad.bind(3,4);
    s.bind(11,'X');
    s.bind(11,VK_ESCAPE);
    s.save(ini);
    auto r = Settings::load(ini);
    check(r.steeringWheel == s.steeringWheel);
    {
        auto prefs = r;
        f355::wheel::Device padDevice,standard,dd1,custom;
        using f355::wheel::Mode;
        check(!padDevice.identify(0x045e,0x028e,10,false,Mode::off,{}));
        check(standard.identify(42,33,12,true,Mode::off,{}));
        check(standard.mapping.brakeAxis==2 && !standard.mapping.up && !standard.mapping.down);
        check(dd1.identify(0x0eb7,6,108,false,Mode::off,{}) && dd1.dd1() && !dd1.legacy);
        check(custom.identify(42,33,12,false,Mode::original,standard.mapping) && custom.legacy);
        check(custom.mode==Mode::original && !custom.supportsFeedback());
        f355::wheel::Device a,b;
        a.id = std::wstring(44,L'1');
        b.id = std::wstring(44,L'2');
        a.name = b.name = L"Identical wheels";
        a.usable = b.usable = true;
        a.force = true;
        check(a.supportsFeedback() && !b.supportsFeedback());
        f355::wheel::Devices devices{{a,b}};
        check(!devices.selected(prefs.wheelChoice));
        devices.list[0].legacy = true;
        check(devices.selected(prefs.wheelChoice)==&devices.list[0]);
        devices.list[1].legacy = true;
        check(!devices.selected(prefs.wheelChoice));
        const auto testIni = dir/"rigs.ini";
        prefs.selectWheel(testIni,devices.list[0]);
        check(prefs.steeringWheel==s.steeringWheel && !prefs.wheelChoice.feedback);
        prefs.wheelChoice.feedback = true;
        check(a.feedbackEnabled(prefs.wheelChoice) && !b.feedbackEnabled(prefs.wheelChoice));
        prefs.save(testIni);
        prefs = Settings::load(testIni);
        check(prefs.wheelChoice.feedback && prefs.wheelChoice.enabled && prefs.wheelChoice.id==a.id);
        std::swap(devices.list[0],devices.list[1]);
        check(devices.selected(prefs.wheelChoice)==&devices.list[1]);
        devices.list.pop_back();
        check(!devices.selected(prefs.wheelChoice));
        prefs.selectWheel(testIni,b);
        check(prefs.steeringWheel==f355::wheel::Preferences{} && !prefs.wheelChoice.feedback);
        prefs.steeringWheel.gain = 17;
        prefs.wheelChoice.enabled = false;
        prefs.save(testIni);
        prefs = Settings::load(testIni);
        check(!devices.selected(prefs.wheelChoice) && prefs.wheelChoice.id==b.id);
        prefs.selectWheel(testIni,a);
        check(prefs.steeringWheel==s.steeringWheel && prefs.wheelChoice.feedback);
        prefs.selectWheel(testIni,b);
        check(prefs.steeringWheel.gain==17 && !prefs.wheelChoice.feedback);
        const auto before = prefs;
        auto& axes = prefs.steeringWheel.calibration.axes;
        axes[0] = {100,29990,60111,0,1,true};
        axes[1] = {10,32768,61000,1,2,false};
        axes[2] = {33,32768,45000,2,10,true};
        const auto expected = prefs.steeringWheel.calibration;
        check(!before.samePreferences(prefs));
        check(Settings::load(testIni).steeringWheel.calibration==f355::wheel::Calibration{});
        using f355::wheel::Rims;
        using f355::wheel::RimButtons;
        const auto base=RimButtons::defaults(b.mapping,1);
        auto& rims=prefs.steeringWheel.rims;
        check(rims.list.empty() && rims.buttons(base)==base);
        check(rims.saveName(L"Porsche Endurance",false,base));
        rims.edit(base).buttons.assign(RimButtons::primary(RimButtons::b),128);
        check(rims.saveName(L"Formula v2.5",true,base));
        check(rims.buttons(base).codes[RimButtons::primary(RimButtons::b)]==128);
        rims.edit(base).buttons.assign(RimButtons::primary(RimButtons::b),144);
        check(!rims.saveName(L"porsche endurance",false,base));
        check(!rims.saveName(L"Bad|name",true,base) && !rims.saveName(L"",false,base));
        const auto profiles=rims;
        check(Rims::decode(profiles.encode())==profiles);
        const auto legacy=Rims::decode(L"0|Porsche Endurance,5,6,1,2,10,7,12,4,129,131,132,130");
        check(legacy.name()==L"Porsche Endurance");
        const auto migrated=legacy.buttons(base);
        check(migrated.codes==std::array<unsigned,24>{7,2,12,1,4,10,129,0,131,0,132,0,130,0,5,0,6,0});
        check(Rims::decode(legacy.encode())==legacy);
        const auto paired=Rims::decode(L"v2:0|Porsche Endurance,7,0,11,0,1,0,129,5,131,6,132,0,130,0");
        check(paired.buttons(base).codes==std::array<unsigned,24>{7,0,11,0,1,0,129,0,131,0,132,0,130,0,5,0,6,0});
        auto v3=Rims::decode(L"v3:0|Porsche Endurance,7,0,11,0,1,0,129,0,131,0,132,0,130,0,5,0,6,0");
        check(v3==paired);
        v3.edit(base).buttons.assign(RimButtons::primary(RimButtons::lookBehind),8);
        auto v4=Rims::decode(L"v4:0|Porsche Endurance,7,0,11,0,1,0,129,0,131,0,132,0,130,0,5,0,6,0,8,0");
        check(v4==v3);
        v4.edit(base).buttons.assign(RimButtons::secondary(RimButtons::lookRight),10);
        v4.edit(base).buttons.assign(RimButtons::primary(RimButtons::lookLeft),9);
        check(Rims::decode(v4.encode())==v4);
        check(Rims::decode(v3.encode())==v3);
        check(Rims::decode(paired.encode())==paired);
        const auto reversed=Rims::decode(L"v2:0|Reversed,7,0,11,0,1,0,5,129,6,131,132,0,130,0");
        check(reversed.buttons(base)==paired.buttons(base));
        const auto noHat=Rims::decode(L"v2:0|No hat,0,0,0,0,0,0,5,0,6,0,0,0,0,0");
        check(!noHat.list.empty() && noHat.buttons(base)==RimButtons::defaults(b.mapping,0));
        check(Rims::decode(L"v3:0|Short,7,0,11,0,1,0,129,5,131,6,132,0,130,0").list.empty());
        check(Rims::decode(L"v3:0|Clash,7,0,11,0,1,0,129,0,131,0,132,0,130,0,5,129,6,0").list.empty());
        const auto shared=Rims::decode(L"0|Shared,5,6,1,2,10,2,1,10,129,131,132,130");
        check(shared.size()==1 && !shared.list.empty() && shared.buttons(base).codes[1]==0);
        check(Rims::decode(L"v2:0|Clash,1,1,0,0,0,0,0,0,0,0,0,0,0,0").list.empty());
        check(Rims::decode(L"v2:0|Short,1,2,3").list.empty());
        check(Rims::decode(L"0|Partial,1,2,3").list.empty());
        check(Rims::decode(L"0|Clash,1,1,0,0,0,0,0,0,0,0,0,0").list.empty());
        check(Rims::decode(L"1|Bad,1,2,0,0,0,0,0,0,0,0,0,0").list.empty());
        check(Rims::decode(L"0|Bad,145,0,0,0,0,0,0,0,0,0,0,0").list.empty());
        check(Settings::load(testIni).steeringWheel.rims.list.empty());
        f355::wheel::Sources sources;
        check(prefs.steeringWheel.sources==sources);
        sources.axes[1]={std::wstring(44,L'c'),6,true};
        sources.axes[2]={std::wstring(44,L'c'),7,false};
        sources.buttons=std::wstring(44,L'd');
        prefs.steeringWheel.sources=sources;
        check(f355::wheel::AxisSource::decode(L"8+").axis==9);
        check(f355::wheel::AxisSource::decode(L"2-fake").axis==9);
        prefs.steeringWheel.gain = 33;
        prefs.selectWheel(testIni,a);
        prefs.save(testIni);
        prefs = Settings::load(testIni);
        check(prefs.steeringWheel.gain==85 && prefs.wheelChoice.feedback);
        check(prefs.steeringWheel.rims.list.empty());
        check(prefs.steeringWheel.calibration==f355::wheel::Calibration{});
        prefs.selectWheel(testIni,b);
        check(prefs.steeringWheel.sources==sources);
        check(prefs.steeringWheel.gain==33 && !prefs.wheelChoice.feedback);
        check(prefs.steeringWheel.calibration==expected && prefs.steeringWheel.rims==profiles);
        check(prefs.steeringWheel.rims.name()==L"Formula v2.5");
        prefs.steeringWheel.rims.cycle(-1);
        check(prefs.steeringWheel.rims.name()==L"Porsche Endurance");
        check(prefs.steeringWheel.rims.buttons(base).codes[RimButtons::primary(RimButtons::b)]==128);
        prefs.save(testIni);
        for (const auto* bad : {L"1,2,3",L"1,2,65000,0,0,0",L"1,32222,67000,0,0,0",
                 L"1,32222,65000,21,0,0",L"1,32222,65000,0,-1,0",L"1,32222,65000,0,2,2",
                 L"1,32222,65000,0,0,1,",L"1,32222,65000,0,2,1oops"}) {
            check(WritePrivateProfileStringW((L"Wheel."+b.id).c_str(),L"SteeringCalibration",bad,testIni.c_str())!=0);
            const auto loaded = Settings::load(testIni).steeringWheel.calibration;
            check(loaded.axes[0]==f355::wheel::AxisCalibration{} && loaded.axes[1]==expected.axes[1]
                  && loaded.axes[2]==expected.axes[2]);
        }
        check(!f355::wheel::validDeviceId(L"bad]") && !f355::wheel::validDeviceId(std::wstring(45,L'1')));
        fs::remove(testIni);
    }
    check(read(hardware,fs::file_size(hardware)).find("ForceGain=18") != std::string::npos);
    fs::remove(hardware);
    r.steeringWheel.overlay = true;
    check(!r.samePreferences(s));
    r.steeringWheel.overlay = false;
    ++r.steeringWheel.mix.kerb;
    check(!r.samePreferences(s));
    --r.steeringWheel.mix.kerb;
    check(r.profile == "driver_2" && r.skip && r.playIntro && r.recordGameplay && !r.wide() && r.fullscreen && !r.vsync);
    check(r.showFPS);
    const auto player = r.desktop(false), replay = r.desktop(true);
    check(player.width == 960 && player.height == 720 && player.resolution == 1440 &&
          player.volume == 65 && player.fullscreen && !player.vsync && player.showFPS);
    check(replay.width == 640 && replay.height == 480 && replay.resolution == 480 &&
          replay.volume == 100 && !replay.fullscreen && replay.vsync && !replay.showFPS);
    check(r.bindings.keys[0] == 'V' && r.bindings.keys[11] == 'X');
    auto sample = r.bindings.sample([](int key){ return key == 'X' || key == VK_DOWN; });
    check(sample.throttle && !sample.brake && sample.buttons == f355::input::Down);
    check(r.samePreferences(s) && r.bindings.gamepad.threshold() == 8192);
    check(r.bindings.gamepad.map({0,0,8000}).steering == 0);
    check(r.bindings.gamepad.map({0,0,32767}).steering == 32767);
    r.bindings.gamepad = {};
    check(!r.samePreferences(s));
    check(r.hostOptions().find("rend.Resolution = 1440") != std::string::npos);
    check(r.hostOptions().find("aica.Volume = 65") != std::string::npos);
    check(read(ini,fs::file_size(ini)).find("Other=kept") != std::string::npos);
    r.view = View::superwide;
    r.save(ini);
    auto ultra = Settings::load(ini);
    check(ultra.wide() && ultra.superwide() && ultra.desktop(false).width == 2560);
    check(ultra.fullscreen && ultra.recordGameplay && ultra.bindings.keys == r.bindings.keys);
    check(renderWidth(ultra.view, ultra.desktop(false).resolution) == 5120);
    check(renderWidth(ultra.view, 720) == 2560 && renderWidth(ultra.view, 960) == 3414);
    check(renderWidth(ultra.view, 480) == 1706 && renderWidth(ultra.view, 1920) == 6826);
    check(ultra.desktop(true).width == 640 && ultra.desktop(true).resolution == 480);
    check(!ultra.fitSuperwide && !ultra.desktop(false).fitSuperwide);
    ultra.fitSuperwide = true;
    ultra.save(ini);
    ultra = Settings::load(ini);
    check(ultra.desktop(false).fitSuperwide && ultra.desktop(false).resolution == 1440);
    check(!ultra.desktop(true).fitSuperwide);
    check(ultra.samePreferences(Settings::load(ini)));
    ultra.view = View::wide;
    check(!ultra.desktop(false).fitSuperwide);
    ultra.view = View::original;
    check(!ultra.desktop(false).fitSuperwide);
    check(read(ini,fs::file_size(ini)).find("Other=kept") != std::string::npos);
    r.view = View::original;
    r.playIntro = r.recordGameplay = r.showFPS = false;
    r.save(ini);
    auto off = Settings::load(ini);
    check(!off.playIntro && !off.recordGameplay && !off.showFPS && off.skip && off.bindings.keys == r.bindings.keys);
    write(ini, "[F355]\r\nKey11=32\r\nKey9=81\r\nKey10=69\r\nPadButton0=5\r\nPadButton1=4\r\n");
    auto upgrade = Settings::load(ini);
    check(upgrade.bindings.keys[11]==VK_SPACE && upgrade.bindings.keys[13]!=VK_SPACE);
    check(upgrade.bindings.gamepad.buttons[0]==5 && upgrade.bindings.gamepad.buttons[5]==8);
    check(upgrade.bindings.gamepad.buttons[1]==4 && upgrade.bindings.gamepad.buttons[6]!=4 &&
          upgrade.bindings.gamepad.buttons[7]!=5);
    check(upgrade.bindings.keys[9]=='Q' && upgrade.bindings.keys[10]=='E' &&
          upgrade.bindings.keys[14]!='Q' && upgrade.bindings.keys[15]!='E');
    upgrade.bind(13,'R');
    upgrade.bindings.gamepad.bind(5,4);
    upgrade.save(ini);
    check(Settings::load(ini).samePreferences(upgrade));
    write(ini, "[F355]\r\nKey12=70\r\nKey11=84\r\n");
    auto old = Settings::load(ini);
    check(old.bindings.keys[12] == 'B' && old.bindings.keys[11] == 'T');
    write(ini, "[F355]\r\nKey0=66\r\nKey12=70\r\nKey11=84\r\n");
    auto custom = Settings::load(ini);
    check(custom.bindings.keys[0] == 'B' && custom.bindings.keys[11] == 'T');
    const auto& keys = custom.bindings.keys;
    check(bindable(keys[12]) && std::count(keys.begin(), keys.end(), keys[12]) == 1);
    write(ini, "[F355]\r\nWidescreen=3\r\nRecordGameplay=1invalid\r\nKey0=67\r\nDeadZone=100\r\nVolume=104\r\nRenderScale=0\r\nFitSuperwide=2\r\n");
    auto fallback = Settings::load(ini);
    check(fallback.view == View::wide && !fallback.fitSuperwide);
    check(fallback.bindings.keys[0] == 'X' && fallback.bindings.gamepad.deadPercent == 10);
    check(!fallback.recordGameplay && fallback.volume == 100 && fallback.scale == 1);
    write(ini, "[F355]\r\nWheelGain=101\r\nWheelRoad=-1\r\nWheelKerb=105\r\nWheelImpact=101\r\nWheelDamping=bad\r\nShowWheelOverlay=2\r\n");
    check(Settings::load(ini).steeringWheel == f355::wheel::Preferences{});
    write(ini, "[F355]\r\nWheelGain=0\r\nWheelRoad=100\r\nWheelKerb=0\r\nWheelImpact=100\r\nWheelDamping=0\r\n");
    check(Settings::load(ini).steeringWheel == f355::wheel::Preferences{0,{100,0,100,0},true});
    write(ini, "[F355]\r\nDeadZone=17\r\nGamepad=5\r\nPadButton0=1\r\nPadButton2=9\r\nSteeringSensitivity=120\r\nBrakeDeadZone=41\r\n");
    f355::input::Gamepad legacyPad;
    legacyPad.deadPercent = 17;
    check(Settings::load(ini).bindings.gamepad == legacyPad);
    fs::remove(ini);
    check(fs::remove(dir));
}
