// SPDX-License-Identifier: GPL-2.0-or-later
// Boundary adapter for a compiler experiment, not a Dreamcast runtime. No CPU
// fallback is linked. Every transfer out of a selected span ends its test case.
#include "dream/runtime/sh4/abi.h"
#include "dream/runtime/sh4/ops.h"
#include "dream/runtime/fenv.h"
#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <vector>
using Words=std::array<std::uint32_t,69>;
using dream::sh4::Ctx;
struct Boundary {};
#ifndef F355_WHOLE_FUNCTIONS
namespace dream::sh4 {
void register_functions(const FunctionEntry*,std::size_t) noexcept {}
void call_indirect(Ctx& c,dream::Memory&,std::uint32_t target) { c.pc=target; throw Boundary{}; }
void resume_miss(Ctx&,dream::Memory&,std::uint32_t) { throw std::runtime_error("unexpected resume"); }
[[noreturn]] void nonlocal_return(Ctx& c,dream::Memory&,std::uint32_t target) { c.pc=target; throw Boundary{}; }
[[noreturn]] void unimplemented(Ctx&,std::uint32_t,std::uint32_t) { throw std::runtime_error("unlowered instruction"); }
}
#else
struct BudgetHooks final : dream::sh4::Hooks {
    void on_poll(Ctx&,dream::Memory&) override { throw std::runtime_error("native function cycle limit"); }
    void on_trapa(Ctx&,dream::Memory&,std::uint32_t) override { throw std::runtime_error("unexpected TRAPA"); }
    void on_rte(Ctx&,dream::Memory&) override { throw std::runtime_error("unexpected RTE"); }
    void on_untranslated(Ctx&,dream::Memory&,std::uint32_t) override { throw std::runtime_error("untranslated function/resume target"); }
};
#endif
void run_case(std::uint32_t,Ctx&,dream::Memory&);
std::uint32_t case_count();
std::uint32_t case_steps(std::uint32_t);
void read(std::istream& in,void* p,std::size_t n) { if(!in.read(static_cast<char*>(p),n)) throw std::runtime_error("truncated input"); }
std::uint32_t word(std::istream& in) { std::uint32_t v; read(in,&v,4); return v; }
void write(std::ostream& out,const void* p,std::size_t n) { if(!out.write(static_cast<const char*>(p),n)) throw std::runtime_error("write failed"); }
void word(std::ostream& out,std::uint32_t v) { write(out,&v,4); }
Ctx load(const Words& s) {
    Ctx c{};
    memcpy(c.r,s.data(),64); memcpy(c.r_bank,s.data()+16,32);
    memcpy(c.fr,s.data()+24,64); memcpy(c.xf,s.data()+40,64);
    c.pc=s[56]; c.sr=s[57]; c.t=c.sr&1; c.pr=s[58]; c.gbr=s[59]; c.vbr=s[60];
    c.ssr=s[61]; c.spc=s[62]; c.sgr=s[63]; c.dbr=s[64]; c.fpul=s[65];
    c.fpscr=s[66]; c.mach=s[67]; c.macl=s[68]; c.next_event=~std::uint64_t{0};
    dream::fenv::apply(dream::fenv::from_fpscr(c.fpscr));
    return c;
}
Words save(const Ctx& c) {
    Words s{};
    memcpy(s.data(),c.r,64); memcpy(s.data()+16,c.r_bank,32);
    memcpy(s.data()+24,c.fr,64); memcpy(s.data()+40,c.xf,64);
    s[56]=c.pc; s[57]=(c.sr&~1u)|(c.t&1u); s[58]=c.pr; s[59]=c.gbr; s[60]=c.vbr;
    s[61]=c.ssr; s[62]=c.spc; s[63]=c.sgr; s[64]=c.dbr; s[65]=c.fpul;
    s[66]=c.fpscr; s[67]=c.mach; s[68]=c.macl;
    return s;
}
int main(int argc,char** argv) {
    unsigned id=0;
    try {
        if(argc!=3) throw std::runtime_error("usage: dream_probe SUITE RESULTS");
        std::ifstream in(argv[1],std::ios::binary); std::ofstream out(argv[2],std::ios::binary);
        char magic[8]; read(in,magic,8);
#ifdef F355_WHOLE_FUNCTIONS
        if(memcmp(magic,"F355OR02",8)) throw std::runtime_error("whole functions require return-boundary suite");
        BudgetHooks hooks; dream::sh4::set_hooks(&hooks);
#else
        if(memcmp(magic,"F355OR01",8)) throw std::runtime_error("wrong suite");
#endif
        const auto count=word(in);
        if(count!=case_count()) throw std::runtime_error("wrong generated case count");
        write(out,"F355RS01",8); word(out,count);
        dream::BareMemory mem;
        std::vector<std::uint8_t> before(dream::BareMemory::kRamSize);
        for(;id<count;++id) {
            if(word(in)!=case_steps(id)) throw std::runtime_error("wrong step count");
#ifdef F355_WHOLE_FUNCTIONS
            const auto stop=word(in);
#endif
            Words s; read(in,s.data(),sizeof(s)); Ctx c=load(s);
#ifdef F355_WHOLE_FUNCTIONS
            if(!stop || c.pr!=stop) throw std::runtime_error("wrong return sentinel");
            c.next_event=100000; // generated loop polls enforce a bounded run
#endif
            memset(mem.ram(),0,before.size());
            const auto patches=word(in);
            if(patches>4096) throw std::runtime_error("patch limit");
            for(unsigned p=0;p<patches;++p) {
                auto offset=word(in),size=word(in);
                if(offset>before.size() || size>before.size()-offset) throw std::runtime_error("patch bounds");
                read(in,mem.ram()+offset,size);
            }
            memcpy(before.data(),mem.ram(),before.size());
            try { run_case(id,c,mem); } catch(const Boundary&) {}
#ifdef F355_WHOLE_FUNCTIONS
            if(c.pr!=stop) throw std::runtime_error("root did not restore PR");
            // The upstream function ABI returns to C++; PC is not maintained at
            // normal C++ returns. Materialize that return only at the test boundary.
            c.pc=stop;
#endif
            s=save(c); word(out,id); write(out,s.data(),sizeof(s));
            std::vector<std::uint32_t> changed;
            for(unsigned page=0;page<before.size();page+=4096) {
                if(!memcmp(before.data()+page,mem.ram()+page,4096)) continue;
                for(unsigned j=page;j<page+4096;++j) if(before[j]!=mem.ram()[j]) changed.push_back(j);
            }
            word(out,static_cast<std::uint32_t>(changed.size()));
            for(auto offset:changed) { word(out,offset); write(out,mem.ram()+offset,1); }
        }
        if(in.peek()!=std::char_traits<char>::eof()) throw std::runtime_error("extra input");
        write(out,"COMPLETE",8); out.flush();
        if(!out) throw std::runtime_error("flush failed");
        std::cout<<count<<" dream-recomp cases completed\n";
    } catch(const std::exception& e) { std::cerr<<"case "<<id<<": "<<e.what()<<"\n"; return 1; }
}
