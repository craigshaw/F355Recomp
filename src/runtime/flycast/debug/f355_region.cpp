// SPDX-License-Identifier: GPL-2.0-or-later
// Observe natural interpreter execution; no CPU/RAM substitution or scheduler changes.
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/registers.h"
#include "../../machine/memory.h"
#endif
#include "f355_region.h"
#include "f355_device.h"
#include "f355_trace.h"
#ifndef F355_MACHINE
#include "hw/sh4/sh4_if.h"
#include "hw/sh4/sh4_mem.h"
#include "hw/sh4/modules/mmu.h"
#include "debug/gdb_server.h"
#endif
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <array>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include <unordered_set>

namespace f355region {
namespace {
struct Region { u32 entry, exit; u64 limit; std::vector<u32> leaders; u32 predecessor=0, rtc=0, exitFrame=0; bool compact=false; };
std::once_flag once;
std::atomic<bool> initialized{false};
std::vector<Region> regions;
size_t next=0;
bool active=false, finished=false;
u64 fetched=0, frameNumber=0, boundaryFrame=0;
u32 boundaries=0, disturbances=0;
FILE* out=nullptr;
u32 previous=0;
u64 fetchHash=14695981039346656037ull;
std::unordered_set<u64> seen;
// Exact positive cache only: collisions and opcode/alias/slot changes still use
// the complete set. key+1 reserves zero for an empty cache entry.
std::array<u64,65536> seenCache{};
std::string directory;
u32 word(FILE* f) { u32 x; if (fread(&x,4,1,f)!=1) throw f355::Error("Truncated region plan"); return x; }
void init() {
    if (initialized.load(std::memory_order_acquire)) return;
    std::call_once(once, [] {
        const char* path=nowide::getenv("F355_REGION_PLAN");
        if (!path || !*path) return;
        const std::string plan(path);
        const char* dest=nowide::getenv("F355_RUN_DIR");
        if (!dest || !*dest) throw f355::Error("Missing region output directory");
        directory=dest;
        std::unique_ptr<FILE,int(*)(FILE*)> in(nowide::fopen(plan.c_str(),"rb"),fclose);
        char magic[8];
        if (!in || fread(magic,1,8,in.get())!=8) throw f355::Error("Invalid region plan");
        const bool framed=memcmp(magic,"F355RG03",8)==0;
        const bool compact=framed || memcmp(magic,"F355RG02",8)==0;
        if (!compact && memcmp(magic,"F355RG01",8)) throw f355::Error("Invalid region plan");
        u32 count=word(in.get());
        if (!count || count>16) throw f355::Error("Region count limit");
        while (count--) {
            Region r{word(in.get()),word(in.get()),word(in.get()),{}};
            if (framed) r.limit|=u64(word(in.get()))<<32;
            u32 leaders=word(in.get());
            if (!r.limit || r.limit>(framed?20000000000ull:compact?2000000000ull:1000000ull) || !leaders || leaders>4096 || (r.entry&1) || (r.exit&1))
                throw f355::Error("Invalid region bounds");
            r.compact=compact;
            if (compact) { r.predecessor=word(in.get()); r.rtc=word(in.get()); }
            if (framed) { r.exitFrame=word(in.get()); if (!r.exitFrame || r.exitFrame>1000000) throw f355::Error("Invalid exit frame"); }
            while (leaders--) r.leaders.push_back(word(in.get()));
            std::sort(r.leaders.begin(),r.leaders.end());
            r.leaders.erase(std::unique(r.leaders.begin(),r.leaders.end()),r.leaders.end());
            regions.push_back(r);
        }
        if (fgetc(in.get())!=EOF) throw f355::Error("Extra region plan data");
        out=nowide::fopen((directory+"/region-events.jsonl").c_str(),"wbx");
        if (!out) throw f355::Error("Cannot create region events");
        setvbuf(out,nullptr,_IOFBF,1024*1024);
        fprintf(out,"{\"type\":\"header\",\"schema\":%u,\"semantics\":\"live_pre_fetch\",\"regions\":%zu}\n",framed?3:compact?2:1,regions.size());
    });
    initialized.store(true,std::memory_order_release);
}
void boundary(const f355::Registers& c,u32 pc) {
    std::array<u32,69> s{};
    memcpy(s.data(),c.r,64); memcpy(s.data()+16,c.r_bank,32);
    memcpy(s.data()+24,c.fr,64); memcpy(s.data()+40,c.xf,64);
    s[56]=pc; s[57]=c.sr.getFull(); s[58]=c.pr; s[59]=c.gbr; s[60]=c.vbr;
    s[61]=c.ssr; s[62]=c.spc; s[63]=c.sgr; s[64]=c.dbr; s[65]=c.fpul;
    s[66]=c.fpscr.full; s[67]=c.mac.h; s[68]=c.mac.l;
    fprintf(out,"{\"type\":\"boundary\",\"region\":%zu,\"index\":%u,\"fetches\":%llu,\"state\":[",next,boundaries++,fetched);
    for (size_t i=0;i<s.size();++i) fprintf(out,"%s%u",i?",":"",s[i]);
    fprintf(out,"]}\n");
}
void snapshot(f355::Registers& ctx,u32 pc,const char* phase) {
    const std::string name="region-"+std::to_string(next)+"-"+phase;
    f355trace::saveSnapshot(directory,out,name.c_str(),ctx,pc);
}
}

void fetch(f355::Registers& ctx,u32 pc,u16 op,bool delaySlot) {
    init();
    if (!out || finished || next>=regions.size()) return;
    const auto& r=regions[next];
    if (!active) {
        if (pc!=r.entry) return;
        if (delaySlot || f355::device::translated() || RAM_SIZE!=16*1024*1024)
            throw f355::Error("Region entry requires a normal MMU-off RAM instruction");
        active=true; fetched=boundaries=disturbances=0;
        previous=0; fetchHash=14695981039346656037ull; seen.clear(); seenCache.fill(0);
        if (r.compact) {
            u32 seed;
            if (!f355trace::rtcSeed(seed) || seed!=r.rtc)
                throw f355::Error("Compact region RTC input differs from its plan");
        }
        fprintf(out,"{\"type\":\"begin\",\"region\":%zu,\"pc\":%u,\"mmu\":false}\n",next,pc);
        snapshot(ctx,pc,"entry");
    }
    if (!delaySlot && (r.exitFrame ? frameNumber>=r.exitFrame : pc==r.exit && (!r.predecessor || previous==r.predecessor))) {
        boundary(ctx,pc); snapshot(ctx,pc,"exit");
        fprintf(out,"{\"type\":\"region_end\",\"region\":%zu,\"fetches\":%llu,\"boundaries\":%u,\"disturbances\":%u}\n",next,fetched,boundaries,disturbances);
        if (r.exitFrame) fprintf(out,"{\"type\":\"frame_exit\",\"frame\":%llu,\"pc\":%u}\n",frameNumber,pc);
        if (r.compact) fprintf(out,"{\"type\":\"fetch_digest\",\"region\":%zu,\"fnv1a64\":\"%016llx\",\"previous\":%u,\"unique\":%zu}\n",next,fetchHash,previous,seen.size());
        active=false; ++next;
        if (next==regions.size()) {
            finish(); f355trace::requestStop();
            ctx.pc=pc; // ReadNexOp has advanced it, but this exit instruction must not execute.
#ifdef F355_MACHINE
            throw f355::Stop{};
#else
            throw debugger::Stop{};
#endif
        }
        return;
    }
    if (fetched>=r.limit || f355::device::translated()) throw f355::Error("Region fetch limit or MMU change");
    bool fresh=false;
    if (r.compact) {
        const u64 key=(u64(pc)<<17)|(u64(op)<<1)|delaySlot;
        auto& cached=seenCache[(pc>>1)&(seenCache.size()-1)];
        if (cached!=key+1) { fresh=seen.insert(key).second; cached=key+1; }
        // Ordered PC, opcode and delay flag, fixed eight-byte little-endian key.
        for (unsigned j=0;j<8;++j) { fetchHash^=(key>>(j*8))&255; fetchHash*=1099511628211ull; }
    }
    const bool newFrame=r.exitFrame && frameNumber!=boundaryFrame;
    bool leader=fresh || newFrame || (r.leaders.size()==2 ? (pc==r.leaders[0] || pc==r.leaders[1])
        : std::binary_search(r.leaders.begin(),r.leaders.end(),pc));
    if (leader && !delaySlot) boundary(ctx,pc);
    if (newFrame && !delaySlot) { boundaryFrame=frameNumber; fprintf(out,"{\"type\":\"frame_boundary\",\"frame\":%llu,\"fetches\":%llu}\n",frameNumber,fetched); fflush(out); }
    if (!r.compact || fresh) fprintf(out,"{\"type\":\"fetch\",\"region\":%zu,\"index\":%llu,\"pc\":%u,\"op\":%u,\"delay\":%s}\n",next,fetched,pc,unsigned(op),delaySlot?"true":"false");
    ++fetched; previous=pc;
}
void event(const char* kind,u32 pc,u32 value) {
    // Initialization occurs on the first fetch, before any region can be active.
    if (out && active && !finished) {
        ++disturbances;
        fprintf(out,"{\"type\":\"disturbance\",\"region\":%zu,\"kind\":\"%s\",\"pc\":%u,\"value\":%u}\n",next,kind,pc,value);
    }
}
void finish() {
    if (!out || finished) return;
    fprintf(out,"{\"type\":\"end\",\"complete\":%s,\"completed_regions\":%zu}\n",next==regions.size()?"true":"false",next);
    const bool bad=ferror(out)!=0;
    const int closed=fclose(out); out=nullptr; finished=true;
    if (bad || closed) throw f355::Error("Cannot finish region capture");
}
void frame(u64 number) { frameNumber=number; }
}
