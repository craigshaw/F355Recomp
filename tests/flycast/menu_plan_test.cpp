// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/flycast/debug/f355_menu_plan.h"
#include "../../src/runtime/input/replay.h"
#include <iostream>
#include <string>

void check(bool ok) { if (!ok) throw std::runtime_error("menu plan check failed"); }
void word(std::string& s,uint32_t n) { for (int i=0;i<4;++i) s.push_back(char(n>>(i*8))); }
f355menu::Plan parse(const std::string& s) {
    FILE* file=tmpfile(); if (!file) throw std::runtime_error("tmpfile failed");
    fwrite(s.data(),1,s.size(),file); rewind(file);
    try { auto p=f355menu::readPlan(file); fclose(file); return p; }
    catch (...) { fclose(file); throw; }
}
void rejects(const std::string& s) {
    bool rejected=false; try { parse(s); } catch (const std::runtime_error&) { rejected=true; }
    check(rejected);
}
struct Input { uint32_t kcode=~0u; int16_t fullAxes[6]{}; uint16_t halfAxes[4]{}; };
int main() {
    f355::input::Replay live;
    live.sample(1, {8});
    check(live.plan().empty());
    live.start();
    check(live.plan().empty());
    live.scanout(1, 0, 10);
    live.sample(1, {});
    auto intro = parse(live.plan());
    check(intro.actions.size() == 1 && intro.actions[0].frame == 1 && !intro.actions[0].buttons);
    live.start();
    live.sample(59, {});
    live.sample(1800, {8});
    live.sample(1808, {});
    live.sample(1811, {4, -32768, 65535, 12345});
    live.sample(1811, {});
    live.sample(1812, {4, -32768, 65535, 12345});
    live.sample(1813, {});
    auto recording = parse(live.plan());
    check(recording.version == 2 && recording.actions.size() == 4);
    check(recording.actions[0].frame == 1800 && recording.actions[1].frame == 1808);
    const auto& change = recording.actions[2];
    check(change.frame == 1811 && change.buttons == 4 && change.steering == -32768 &&
          change.throttle == 65535 && change.brake == 12345 && !change.flags);
    check(recording.actions[3].frame == 1813 && !recording.actions[3].buttons);
    live.sample(1000001, {});
    check(live.plan().empty());
    live.start();
    for (unsigned i = 1; i <= f355menu::MaxActions; ++i) live.sample(i, {i % 2});
    check(parse(live.plan()).actions.size() == f355menu::MaxActions);
    live.sample(f355menu::MaxActions + 1, {1});
    check(live.plan().empty());

    check(live.failed());
    auto run = [](bool playback, unsigned turn, unsigned tick) {
        f355::input::Replay r;
        r.start(playback);
        r.scanout(1, 0x8000, 22);
        r.sample(1, {turn}, tick);
        r.scanout(2, 0x8004, 25);
        auto result = r.fingerprint();
        r.sample(2, {8}, 26); // Closing partway into the last scanout.
        check(result == r.fingerprint() && r.frames() == 2 && !r.failed());
        check(playback == r.plan().empty());
        return result;
    };
    check(run(false, 4, 23) == run(true, 4, 23));
    check(run(false, 4, 23) != run(true, 8, 23));
    check(run(false, 4, 23) != run(true, 4, 24));
    live.start();
    live.scanout(1, 0, 10);
    live.sample(1, {4});
    live.scanout(3, 0, 20);
    check(live.failed() && live.plan().empty());

    // A restore starts a fresh segment, including the partial scanout.
    live.start(false, 5500);
    live.sample(5500, {8}, 17);
    live.scanout(5501, 0x8000, 22);
    live.sample(5501, {}, 23);
    live.scanout(5502, 0x8004, 25);
    auto segment = parse(live.plan());
    check(segment.actions.size() == 2 && segment.actions[0].frame == 1
          && segment.actions[0].buttons == 8 && segment.actions[1].frame == 2);
    f355::input::Replay replay;
    replay.start(true, 90);
    replay.sample(90, {8}, 17);
    replay.scanout(91, 0x8000, 22);
    replay.sample(91, {}, 23);
    replay.scanout(92, 0x8004, 25);
    check(!live.failed() && !replay.failed() && live.fingerprint() == replay.fingerprint());
    live.start(false, 5700);
    auto idle = parse(live.plan());
    check(!live.frames() && idle.actions.size() == 1 && idle.actions[0].frame == 1
          && !idle.actions[0].buttons);

    std::string old="F355MN01"; word(old,2);
    for (auto n:{1800u,8u,0u,1808u,0u,0u}) word(old,n);
    auto legacy=parse(old); check(legacy.version==1 && legacy.actions.size()==2);
    check(legacy.actions[0].steering==0 && legacy.actions[0].throttle==0);
    std::string analog="F355MN02"; word(analog,2);
    for (auto n:{20u,4u,3u,uint32_t(-32768),65535u,12345u,28u,0u,0u,32767u,0u,0u}) word(analog,n);
    auto plan=parse(analog); check(plan.version==2 && plan.actions[1].steering==32767);
    Input inputs[4]; inputs[3].kcode=0; inputs[0].fullAxes[1]=15000;
    plan.actions[0].apply(inputs);
    check(inputs[0].kcode==~4u && inputs[0].fullAxes[0]==-32768 && inputs[0].fullAxes[1]==0);
    check(inputs[0].halfAxes[0]==12345 && inputs[0].halfAxes[1]==65535 && inputs[3].kcode==~0u);
    legacy.actions[1].apply(inputs);
    check(inputs[0].kcode==~0u && inputs[0].fullAxes[0]==0 && inputs[0].halfAxes[1]==0);
    for (size_t n=0;n<analog.size();++n) rejects(analog.substr(0,n));
    rejects(analog+"x"); rejects(old+"x");
    for (auto offset:{12u,16u,20u,24u,28u,32u}) {
        auto invalid=analog; for (unsigned i=0;i<4;++i) invalid[offset+i]=char(0x7f); rejects(invalid);
    }
    auto unordered=analog; for (unsigned i=0;i<4;++i) unordered[36+i]=analog[12+i]; rejects(unordered);
    auto zero=old; for (unsigned i=8;i<12;++i) zero[i]=0; rejects(zero);
    std::string dense="F355MN02";word(dense,300);
    for(uint32_t frame=1;frame<=300;++frame) for(auto n:{frame,0u,0u,uint32_t(int(frame)-150),65535u,0u}) word(dense,n);
    check(parse(dense).actions.size()==300);
    std::string excessive="F355MN02";word(excessive,f355menu::MaxActions+1);rejects(excessive);
    std::cout << "Menu plan versions, analog mapping, release, truncation and range checks passed\n";
}
