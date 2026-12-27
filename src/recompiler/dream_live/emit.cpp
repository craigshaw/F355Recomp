// SPDX-License-Identifier: GPL-2.0-or-later
// Use the pinned public emitter API; keep its generated instruction bodies intact.
#include "dream/translator/emit.h"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
int main(int argc,char** argv) {
    try {
        if(argc!=3) throw std::runtime_error("usage: f355_fp_emit OPCODES OUTPUT.cpp");
        std::ifstream input(argv[1]);
        if(!input) throw std::runtime_error("cannot open opcodes");
        dream::translator::Image image; image.base=0x0c000000;
        std::vector<dream::translator::FunctionSpec> functions;
        unsigned opcode;
        while(input>>std::hex>>opcode) {
            if(opcode>65535) throw std::runtime_error("opcode out of range");
            std::ostringstream name; name<<"f355_fp_"<<std::hex<<std::setfill('0')<<std::setw(4)<<opcode;
            const auto pc=image.base+static_cast<unsigned>(image.bytes.size());
            functions.push_back({pc,pc+2,name.str(),0xffffffffu,true,true});
            // One original opcode per bounded function. The unused gap prevents
            // the emitter from tail-calling the next kernel at its fallthrough.
            image.bytes.insert(image.bytes.end(),{static_cast<uint8_t>(opcode),static_cast<uint8_t>(opcode>>8),0,0});
        }
        if(!input.eof() || functions.empty()) throw std::runtime_error("invalid opcode list");
        dream::translator::EmitOptions options;
        options.fold_literals=false; options.irq_checks=false;
        const auto result=dream::translator::emit_unit(image,functions,options);
        if(result.unlowered || result.instructions!=functions.size()) {
            std::cerr<<"instructions="<<result.instructions<<" expected="<<functions.size()<<" unlowered="<<result.unlowered<<"\n";
            for(const auto& warning:result.warnings) if(warning.find("unknown here")==std::string::npos) std::cerr<<warning<<"\n";
            throw std::runtime_error("incomplete kernel lowering");
        }
        std::ofstream output(argv[2]); output<<result.source; output.flush();
        if(!output) throw std::runtime_error("cannot save generated kernels");
        std::cout<<"{\"instructions\":"<<result.instructions<<",\"unlowered\":"<<result.unlowered
                 <<",\"runtime_mode_branches\":"<<result.fp_runtime_branches<<"}\n";
    } catch(const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
}
