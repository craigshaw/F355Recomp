// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "cases.h"
#include "fast_region.h"

namespace cases {
// Keep the capture's bit patterns while exposing actual float objects.
struct Banks {
    Words& w;
    Word oldFpscr;
    float fr[16], xf[16];
    explicit Banks(Words& words) : w(words), oldFpscr(w[66]) {
        std::memcpy(fr, w.data()+24, sizeof(fr));
        std::memcpy(xf, w.data()+40, sizeof(xf));
    }
    f355::cpu::fast::Registers view() {
        return {{w[68], w[67]}, w.data()+16, w[59], w[61], w[62], w[63], w[64], w[60],
                w[57], w[65], w[66], oldFpscr, fr, xf};
    }
    void save() const {
        std::memcpy(w.data()+24, fr, sizeof(fr));
        std::memcpy(w.data()+40, xf, sizeof(xf));
    }
};
} // namespace cases
