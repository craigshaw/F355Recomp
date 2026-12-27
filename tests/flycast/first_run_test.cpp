// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/app/first_run.h"
#include <cstdio>

// Render the actual first-run views without a desktop, disc or player profile.
// An optional output directory records each state for a visual check.
int wmain(int argc, wchar_t** argv) {
    using namespace f355::app;
    using namespace f355::app::ui;
    using Step = FirstRun::Step;
    using Dialog = FirstRun::Dialog;
    using Command = FirstRun::Command;
    if (argc != 2 && argc != 3) return 2;
    GraphicsSession graphics;
    Gdiplus::Bitmap poster(argv[1]);
    require(poster.GetLastStatus() == Gdiplus::Ok, "Missing launcher art");
    Settings saved, draft;
    FirstRun page;
    auto render = [&](const wchar_t* name, std::initializer_list<Command> expected) {
        Gdiplus::Bitmap image(width,height,PixelFormat32bppPARGB);
        std::vector<Command> commands;
        {
            Canvas c(image,1);
            firstRunPoster(c,&poster);
            FirstRunView view{c,page,saved,draft,[&](Gdiplus::RectF rect,Command command,int) {
                require(rect.X >= 0 && rect.Y >= 0 && rect.GetRight() <= width && rect.GetBottom() <= height,
                        "Offscreen first-run control");
                commands.push_back(command);
                return false;
            }};
            view.draw(37,182,false);
        }
        require(std::equal(commands.begin(),commands.end(),expected.begin(),expected.end()),
                "Unexpected first-run controls or focus order");
        if (argc == 3) {
            constexpr CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
            auto path = fs::path(argv[2]) / name;
            require(image.Save(path.c_str(),&png) == Gdiplus::Ok, "Cannot save first-run preview");
        }
    };
    require(page.acceptsDrop(), "Missing drop target");
    render(L"welcome.png",{Command::browse,Command::help});
    page.dialog = Dialog::help;
    require(!page.acceptsDrop(), "Drop target active behind help");
    render(L"guide.png",{Command::browse,Command::back});
    page.dialog = Dialog::none;
    page.source = L"F355 Challenge - Passione Rossa (USA).chd";
    page.step = Step::identifying;
    render(L"identify.png",{Command::back});
    page.step = Step::problem;
    page.problem = L"Track file missing";
    page.detail = L"Missing or linked track file track03.bin. Keep all original tracks beside the GDI or CUE file.";
    render(L"problem.png",{Command::browse,Command::back,Command::help});
    page.step = Step::review;
    render(L"review.png",{Command::install,Command::browse,Command::back});
    page.step = Step::installing;
    require(!page.acceptsDrop(), "Source can change during installation");
    render(L"progress.png",{Command::back});
    page.step = Step::driver;
    require(!page.acceptsDrop(), "Drop target active during driver creation");
    const auto form = {Command::name,Command::country,Command::country,Command::country,Command::country,
                       Command::create,Command::back};
    render(L"new.png",form);
    for (auto ch : std::wstring(L"craig1\b")) page.type(ch);
    require(page.driver.name == "CRAIG" && page.driver.country == "US", "Driver name entry");
    page.driver.country = "CA";
    require(page.countryFocus() == 2 && driverLabel(page.driver,"original") == L"CRAIG   ·   CA",
            "Show the current A1 name and country after an in-game rename");
    require(driverLabel({},"default") == L"Default driver" && driverLabel({},"old_profile") == L"old_profile",
            "Preserve existing profiles without a driver name");
    render(L"driver.png",form);
    page.fromProfiles = true;
    page.type(L'_');
    require(page.driver.name == "CRAIG" && !page.error.empty(), "Invalid driver character");
    render(L"invalid.png",form);
    for (auto ch : std::wstring(L"1234567")) page.type(ch);
    require(page.error.empty() && page.driver.name == "CRAIG1234567", "Maximum driver name");
    page.type(L'8');
    require(!page.error.empty() && page.driver.name == "CRAIG1234567", "Driver name overflow");
    page.fromProfiles = false;
    page.driver = {"CRAIG","CA"};
    page.step = Step::ready;
    require(!page.acceptsDrop(), "Drop target active after installation");
    render(L"ready.png",{Command::play,Command::setup,Command::launcher});
    page.driver = {};
    render(L"default.png",{Command::play,Command::setup,Command::launcher});
    page.dialog = Dialog::quick;
    render(L"quick.png",{Command::field,Command::field,Command::field,Command::save,Command::back});
    page.dropdown = 0;
    render(L"camera.png",{Command::pick,Command::pick,Command::pick});
    page.pick(draft,2);
    page.dropdown = 1;
    page.pick(draft,1);
    page.dropdown = 2;
    render(L"resolution.png",{Command::pick,Command::pick,Command::pick,Command::pick});
    page.pick(draft,2);
    require(draft.superwide() && draft.fullscreen && draft.scale == 3, "Quick setup choices");
    require(!saved.superwide() && !saved.fullscreen && saved.scale == 1, "Uncommitted settings changed");
    std::puts("First-run rendering, focus order and quick setup passed");
}
