// SPDX-License-Identifier: GPL-2.0-or-later
#include "runtime.h"
#include <fstream>
#include <iostream>
#include <string>

uint32_t region_count();
uint32_t region_entry(uint32_t);
uint32_t region_exit(uint32_t);
uint32_t region_max_dispatches(uint32_t);
bool region_step(uint32_t,State&,Memory&);
void region_protect(uint32_t,Memory&);

void input(const std::string& path,void* data,size_t size) {
    std::ifstream f(path,std::ios::binary);
    if (!f.read(static_cast<char*>(data),size) || f.peek()!=std::char_traits<char>::eof())
        throw std::runtime_error("invalid input size: "+path);
}
void write(std::ostream& f,const void* data,size_t size) {
    if (!f.write(static_cast<const char*>(data),size)) throw std::runtime_error("output write failed");
}
void word(std::ostream& f,uint32_t x) { write(f,&x,4); }
int main(int argc,char** argv) {
    uint32_t id=0,dispatches=0;
    State state;
    try {
        if (argc!=2) throw std::runtime_error("usage: connected_test ARTIFACT_DIRECTORY");
        const std::string directory=argv[1];
        std::ofstream trace(directory+"/aot-boundaries.bin",std::ios::binary);
        write(trace,"F355BN01",8);word(trace,region_count());
        for (;id<region_count();++id) {
            const std::string prefix=directory+"/region-"+std::to_string(id);
            Memory memory;
            std::array<uint32_t,69> words;
            input(prefix+"-entry.state.bin",words.data(),sizeof(words));state.load(words);
            input(prefix+"-entry.ram.bin",memory.bytes.data(),memory.bytes.size());
            if (state.pc!=region_entry(id)) throw std::runtime_error("region entry PC mismatch");
            region_protect(id,memory);
            dispatches=0;
            while (true) {
                words=state.save();word(trace,id);word(trace,dispatches);write(trace,words.data(),sizeof(words));
                if (state.pc==region_exit(id)) break;
                if (dispatches>=region_max_dispatches(id)) throw std::runtime_error("region dispatch budget exhausted");
                if (!region_step(id,state,memory)) throw std::runtime_error("unknown guest-PC destination; no fallback");
                ++dispatches;
            }
            std::ofstream ram(prefix+"-aot.ram.bin",std::ios::binary);
            write(ram,memory.bytes.data(),memory.bytes.size());ram.flush();
            if (!ram) throw std::runtime_error("RAM flush failed");
            std::cout<<"Region "<<id<<": "<<dispatches<<" dispatches, exit PC 0x"<<std::hex<<state.pc<<std::dec<<"\n";
        }
        write(trace,"COMPLETE",8);trace.flush();
        if (!trace) throw std::runtime_error("trace flush failed");
    } catch (const std::exception& error) {
        std::cerr<<"Region "<<id<<", dispatch "<<dispatches<<", guest PC 0x"<<std::hex<<state.pc<<std::dec<<": "<<error.what()<<"\n";
        return 1;
    }
}
