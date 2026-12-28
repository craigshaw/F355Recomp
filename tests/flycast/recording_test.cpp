// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "../../src/runtime/app/recording.h"

using namespace f355::app;

static void check(bool ok) {
    require(ok, "Recording test failed");
}

template<class F>
static void rejects(F f) {
    try { f(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Accepted invalid recording");
}

int main() {
    const auto root = fs::current_path() / ("recording-test-" + std::to_string(GetCurrentProcessId()));
    check(fs::create_directory(root));
    auto cards = std::make_unique<Pair>();
    (*cards)[1][42] = 7;
    f355::input::Replay live;
    live.start();
    live.sample(1800, {8});
    live.sample(1811, {4, -32768, 65535, 45});
    Recording session{{{"frames", 25000u}, {"wide", true}}, encode(*cards), live.plan()};
    session.publish(root);
    const auto latest = root / "latest.f355rec";
    const auto longest = root / "longest.f355rec";
    const auto good = session.pack();
    check(read(latest, good.size()) == good && read(longest, good.size()) == good);
    (*cards)[1][42] = 123;
    auto replay = Recording::load(latest);
    decode(replay.initial, *cards);
    check((*cards)[1][42] == 7 && replay.info == session.info && replay.plan == session.plan);

    check(good.substr(0, 8) == "F355RC01" && replay.snapshot.empty());
    // Snapshot bytes are opaque here. The host verifies the seal before loading.
    live.start(false, 310);
    live.sample(310, {4});
    live.sample(311, {});
    Recording resumed{{{"frames", 1u}, {"snapshot_bytes", 5u}, {"profile", "test"}},
                      session.initial, live.plan(), std::string("a\0b\nc", 5)};
    resumed.publish(root);
    replay = Recording::load(latest);
    check(resumed.pack().substr(0, 8) == "F355RC02" && replay.snapshot == resumed.snapshot
          && replay.initial == resumed.initial && replay.plan == resumed.plan
          && read(longest, good.size()) == good);
    using f355::presentation::View;
    live.start(false,310,View::superwide);
    for (auto view : {View::superwide, View::wide, View::wide, View::original}) {
        check(live.viewAtScanout(view) == view);
        live.scanout(311 + live.frames(),0,0);
    }
    check(live.initialView == View::superwide && live.views == f355::input::Replay::ViewChanges{{2,1},{4,0}});
    auto edited = resumed;
    edited.info["frames"] = 4u;
    edited.info["views"] = live.views;
    write(latest,edited.pack());
    Recording::load(latest).startPlayback(90);
    const auto& changes = f355::input::liveReplay.views;
    check(changes == live.views);
    View current = View::superwide;
    for (auto expected : {View::superwide, View::wide, View::wide, View::original}) {
        auto& player = f355::input::liveReplay;
        current = player.viewAtScanout(current);
        check(current == expected);
        player.scanout(91 + player.frames(),0,0);
    }
    live.start(false,555,View::original);
    check(live.initialView == View::original && live.views.empty());
    for (const auto& invalid : std::vector<f355::input::Replay::ViewChanges>{
            {{1,3}}, {{0,1}}, {{5,0}}, {{1,1},{1,2}}, {{3,0},{2,2}}}) {
        edited.info["views"] = invalid;
        rejects([&] { edited.pack(); });
    }
    auto bad = resumed;
    bad.info["snapshot_bytes"] = 6u;
    rejects([&] { bad.publish(root); });
    bad = resumed;
    bad.snapshot.clear();
    rejects([&] { bad.pack(); });
    bad = resumed;
    bad.info["frames"] = 0u;
    rejects([&] { bad.pack(); });
    bad.info["stop"] = {{"pc", 100u}};
    rejects([&] { bad.pack(); }); // second action would be past the stop
    live.start(false, 310);
    bad.plan = live.plan();
    write(latest, bad.pack());
    check(Recording::load(latest).frames() == 0);
    auto corrupt = resumed.pack();
    corrupt[corrupt.find('\n') + 1 + Recording::profileBytes] ^= 1;
    write(latest, corrupt);
    rejects([&] { Recording::load(latest); });

    // A shorter play replaces only latest. No directory-wide rotation.
    const auto keep = root / "personal.f355rec";
    write(keep, "untouched");
    session.info["frames"] = 1900u;
    session.publish(root);
    check(Recording::load(latest).frames() == 1900 && read(longest, good.size()) == good);
    session.info["frames"] = 99999u;
    session.publish(root);
    check(Recording::load(longest).frames() == 99999 && read(keep, 9) == "untouched");

    // A bad plan must never displace a usable session.
    auto invalid = session;
    invalid.info["frames"] = 1801u;
    rejects([&] { invalid.publish(root); });
    invalid.info["frames"] = 1000001u;
    rejects([&] { invalid.pack(); });
    invalid = session;
    invalid.plan[20] = 1; // Developer screenshot flag.
    rejects([&] { invalid.pack(); });
    invalid = session;
    invalid.plan.pop_back();
    rejects([&] { invalid.pack(); });
    invalid = session;
    invalid.plan[7] = '1';
    rejects([&] { invalid.pack(); });
    check(Recording::load(latest).frames() == 99999);
    for (size_t pos : {size_t(0), size_t(10), size_t(300), good.size()-40, good.size()-1}) {
        auto damaged = good;
        damaged[pos] ^= 1;
        write(latest, damaged);
        rejects([&] { Recording::load(latest); });
    }
    write(latest, good.substr(1));
    rejects([&] { Recording::load(latest); });
    write(latest, good + "more");
    rejects([&] { Recording::load(latest); });
    check(fs::remove(latest) && fs::remove(longest) && fs::remove(keep) && fs::remove(root));
}
