// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "cases.h"
#include "hw/sh4/sh4_cycles.h"

namespace cases {
inline void load(Sh4Context& c, const Words& w) {
    std::memcpy(c.r, w.data(), 64);
    std::memcpy(c.r_bank, w.data()+16, 32);
    std::memcpy(c.fr, w.data()+24, 64);
    std::memcpy(c.xf, w.data()+40, 64);
    c.pc=w[56]; c.sr.setFull(w[57]); c.pr=w[58]; c.gbr=w[59]; c.vbr=w[60];
    c.ssr=w[61]; c.spc=w[62]; c.sgr=w[63]; c.dbr=w[64]; c.fpul=w[65];
    c.fpscr.full=w[66]; c.mac.h=w[67]; c.mac.l=w[68];
}

inline void save(const Sh4Context& c, Words& w) {
    std::memcpy(w.data(), c.r, 64);
    std::memcpy(w.data()+16, c.r_bank, 32);
    std::memcpy(w.data()+24, c.fr, 64);
    std::memcpy(w.data()+40, c.xf, 64);
    w[56]=c.pc; w[57]=c.sr.getFull(); w[58]=c.pr; w[59]=c.gbr; w[60]=c.vbr;
    w[61]=c.ssr; w[62]=c.spc; w[63]=c.sgr; w[64]=c.dbr; w[65]=c.fpul;
    w[66]=c.fpscr.full; w[67]=c.mac.h; w[68]=c.mac.l;
}

template<class Codes>
void saveCosts(const Codes& regionOpcodes) {
    std::ofstream costs("costs.txt");
    costs << int(CO) << '\n';
    for (u16 op : regionOpcodes)
        for (int u = 0; u < 6; ++u)
            for (int m = 0; m <= 3; ++m) {
                Sh4Cycles clock;
                clock.aotPipeline({sh4_eu(u),m});
                const int charge = clock.countCycles(op);
                const auto next = clock.aotPipeline();
                costs << op << ' ' << u << ' ' << m << ' ' << charge << ' '
                      << int(next.unit) << ' ' << next.memoryOps-m << '\n';
            }
    costs.close();
}
} // namespace cases
