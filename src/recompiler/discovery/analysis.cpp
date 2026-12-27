// SPDX-License-Identifier: GPL-2.0-or-later
// Thin protocol adapter over the pinned dream-recomp decoder and constant pass.
// No upstream source edits and no guest execution.
#include "dream/translator/sh4/decoder.h"
#include "dream/translator/analysis/constprop.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
using dream::sh4::Op;

int flow(Op op) {
    switch (op) {
    case Op::BT: case Op::BF: case Op::BT_S: case Op::BF_S: return 1;
    case Op::BRA: return 2;
    case Op::BSR: return 3;
    case Op::JMP: case Op::BRAF: return 4;
    case Op::JSR: case Op::BSRF: return 5;
    case Op::RTS: return 6;
    case Op::RTE: case Op::TRAPA: case Op::SLEEP: return 7;
    case Op::Invalid: return 8;
    default: return 0;
    }
}
int target_kind(Op op) {
    switch (op) {
    case Op::BT: case Op::BF: case Op::BT_S: case Op::BF_S:
    case Op::BRA: case Op::BSR: return 1;
    case Op::MOV_W_PCREL: return 2;
    case Op::MOV_L_PCREL: return 3;
    case Op::MOVA: return 4;
    default: return 0;
    }
}
int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string(argv[1]) == "table") {
            for (unsigned raw = 0; raw != 65536; ++raw) {
                const auto i = dream::sh4::decode(static_cast<std::uint16_t>(raw));
                std::cout << '[' << flow(i.op) << ',' << dream::sh4::has_delay_slot(i.op)
                          << ",\"" << dream::sh4::mnemonic(i.op) << "\"," << target_kind(i.op)
                          << ',' << i.imm << ',' << unsigned(i.m) << ',' << i.sh4a_only << "]\n";
            }
        } else if (argc == 4 && std::string(argv[1]) == "constants") {
            std::ifstream in(argv[2], std::ios::binary);
            if (!in) throw std::runtime_error("image missing");
            dream::translator::Image image;
            image.base = static_cast<std::uint32_t>(std::stoul(argv[3], nullptr, 0));
            image.bytes.assign(std::istreambuf_iterator<char>(in), {});
            if (image.bytes.size() > 16 * 1024 * 1024) throw std::runtime_error("image too large");
            std::uint32_t start, pc;
            while (std::cin >> start >> pc) {
                if (start > pc || pc - start > 256 || (start | pc) & 1 || !image.contains(pc, 2)
                    || !image.contains(start, pc - start + 2)) throw std::runtime_error("query bounds");
                auto i = dream::sh4::decode(image.read16(pc));
                if (flow(i.op) != 4 && flow(i.op) != 5) throw std::runtime_error("not indirect");
                bool straight = true;
                for (auto p = start; p < pc; p += 2) {
                    auto prev = dream::sh4::decode(image.read16(p));
                    if (flow(prev.op) || prev.sh4a_only) straight = false;
                }
                const auto value = straight ? dream::translator::constant_at(image, start, pc, i.m, false)
                                            : std::nullopt;
                std::cout << '[' << pc << ',';
                if (value) {
                    const auto target = (i.op == Op::BRAF || i.op == Op::BSRF) ? pc + 4 + *value : *value;
                    std::cout << target;
                } else std::cout << "null";
                std::cout << "]\n";
            }
            if (!std::cin.eof()) throw std::runtime_error("invalid query");
        } else throw std::runtime_error("usage: analysis table | constants IMAGE BASE");
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
