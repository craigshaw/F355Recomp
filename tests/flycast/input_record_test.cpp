// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/flycast/debug/f355_input_record.h"
#include <iostream>
struct Input { uint32_t kcode=~0u; int16_t fullAxes[6]{}; uint16_t halfAxes[4]{}; };
void check(bool ok) { if (!ok) throw std::runtime_error("input recording check failed"); }
int main() {
    f355menu::InputRecorder recording(2);recording.prepare();Input states[4];
    states[0].kcode=~8u;recording.sample(states,0,0);check(states[0].kcode==~0u);
    states[0].kcode=~8u;states[0].fullAxes[0]=-32768;states[0].halfAxes[1]=65535;
    states[0].fullAxes[1]=123;states[3].kcode=0;
    recording.sample(states,1,100);
    check(states[0].fullAxes[1]==0 && states[3].kcode==~0u);
    states[0].fullAxes[0]=32767;recording.sample(states,1,110);
    check(states[0].fullAxes[0]==-32768 && recording.changes.size()==1);
    states[0].fullAxes[0]=32767;recording.sample(states,2,120);
    check(recording.changes.size()==2 && recording.changes[1].poll==4);
    recording.sample(states,3,130);check(recording.changes.size()==2 && !recording.dropped);
    states[0].halfAxes[0]=12345;recording.sample(states,4,140);
    check(recording.dropped==1 && states[0].halfAxes[0]==12345);
    Input replay[4];recording.changes[0].action.apply(replay);
    check(replay[0].fullAxes[0]==-32768 && replay[0].halfAxes[1]==65535 && replay[0].kcode==~8u);
    bool rejected=false;try { recording.sample(states,3,150); } catch(const std::runtime_error&) { rejected=true; }
    check(rejected);
    std::cout << "Frame latch, full-state replay, analog ranges, unused controls and capacity checks passed\n";
}
