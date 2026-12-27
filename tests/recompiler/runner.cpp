// SPDX-License-Identifier: GPL-2.0-or-later
#include <algorithm>
#include "runtime.h"
#include <fstream>
#include <iostream>
#include <string>

void run_case(uint32_t id, State&, Memory&);
uint32_t case_count();
uint32_t case_steps(uint32_t id);

void read(std::istream& in, void* p, size_t size) {
    if (!in.read(static_cast<char*>(p),size)) throw std::runtime_error("truncated suite");
}
uint32_t word(std::istream& in) { uint32_t x; read(in,&x,4); return x; }
void write(std::ostream& out, const void* p, size_t size) {
    if (!out.write(static_cast<const char*>(p),size)) throw std::runtime_error("output write failure");
}
void word(std::ostream& out, uint32_t x) { write(out,&x,4); }
int main(int argc, char** argv) {
    uint32_t current=0;
    try {
        if (argc!=3) throw std::runtime_error("usage: aot_test SUITE RESULTS");
        std::ifstream input(argv[1],std::ios::binary);
        std::ofstream output(argv[2],std::ios::binary);
        char magic[8]; read(input,magic,8);
        if (memcmp(magic,"F355OR01",8)) throw std::runtime_error("unsupported suite schema");
        const auto count=word(input);
        if (count!=case_count()) throw std::runtime_error("suite/generated case count mismatch");
        write(output,"F355RS01",8); word(output,count);
        Memory mem;
        for (;current<count;++current) {
            if (word(input)!=case_steps(current)) throw std::runtime_error("case step count mismatch");
            std::array<uint32_t,69> words; read(input,words.data(),sizeof(words));
            State s; s.load(words);
            std::fill(mem.bytes.begin(),mem.bytes.end(),uint8_t(0));
            const auto patches=word(input);
            if (patches>4096) throw std::runtime_error("patch limit");
            for (uint32_t p=0;p<patches;++p) {
                const auto off=word(input), length=word(input);
                if (off>Memory::size || length>Memory::size-off) throw std::runtime_error("patch outside RAM");
                read(input,mem.bytes.data()+off,length);
            }
            const auto before=mem.bytes;
            run_case(current,s,mem);
            words=s.save(); word(output,current); write(output,words.data(),sizeof(words));
            std::vector<uint32_t> changed;
            for (uint32_t page=0;page<Memory::size;page+=4096) {
                if (!memcmp(before.data()+page,mem.bytes.data()+page,4096)) continue;
                for (uint32_t i=page;i<page+4096;++i) if (before[i]!=mem.bytes[i]) changed.push_back(i);
            }
            word(output,uint32_t(changed.size()));
            for (auto off:changed) { word(output,off); write(output,&mem.bytes[off],1); }
        }
        if (input.peek()!=std::char_traits<char>::eof()) throw std::runtime_error("extra suite data");
        write(output,"COMPLETE",8); output.flush();
        if (!output) throw std::runtime_error("output flush failure");
        std::cout<<count<<" generated cases completed\n";
    } catch (const std::exception& e) {
        std::cerr<<"case "<<current<<": "<<e.what()<<"\n";
        return 1;
    }
}
