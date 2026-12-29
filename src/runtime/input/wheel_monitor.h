// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "wheel_rims.h"
#include "wheel_sources.h"
#include <array>
#include <bitset>

namespace f355::wheel {

// Display-only samples. Never advance Feed, consume shift edges or write
// settings while testing an unselected wheel in the launcher.
struct MonitorFrame {
    enum class Status { waiting, live, unavailable, paused };
    Status status = Status::waiting;
    input::State mapped{};
    AxisFrame axes;
    std::array<std::int32_t,3> raw{};
    std::array<Axis,3> ranges{};
    std::bitset<128> held;
    unsigned lastButton = 0, lastControl = 0;
    std::uint64_t presses = 0;
    std::array<unsigned,4> hats{}; // 0 at rest, 1..8 clockwise from up.
    unsigned hatCount = 0;

    // Collapse matching buffered and polled edges. Do not guess which
    // control the user wanted if several arrive together.
    static constexpr unsigned ambiguous = 145;
    static void record(unsigned& fresh, unsigned code) {
        if (code) fresh = fresh && fresh!=code ? ambiguous : code;
    }
    static unsigned cardinal(unsigned i, unsigned angle) {
        if (angle>=36000) return 0;
        return ((angle+2250)/4500)%2 ? ambiguous : hatControl(i,angle);
    }
    bool down(unsigned code) const {
        if (!code || code>144) return false;
        if (code<=128) return held[code-1];
        return hats[(code-129)/4]==1+2*((code-129)%4);
    }

    void sample(const Mapping& mapping, const std::int32_t* axes, const unsigned char* buttons,
                unsigned count, const std::uint32_t* pov, unsigned povCount, unsigned lastPress) {
        status = Status::live;
        const auto& p = mapping.profile;
        unsigned at = 0;
        for (auto i : {p.steeringAxis,p.throttleAxis,p.brakeAxis}) {
            raw[at] = axes[i];
            ranges[at++] = mapping.axes[i];
        }
        mapped = mapping.sample(axes,0,0xffffffff);
        unsigned fresh = 0;
        for (unsigned i=0;i<held.size();++i) {
            const bool down = i<count && (buttons[i]&0x80);
            if (down && !held[i]) {
                lastButton=i+1;
                record(fresh,lastButton);
            }
            held[i] = down;
        }
        // A complete press and release can occur between display frames.
        if (lastPress && lastPress<=count && lastPress<=held.size()) lastButton=lastPress;
        if (lastPress>128 || lastPress<=count) record(fresh,lastPress);
        hatCount = std::min(4u,povCount);
        for (unsigned i=0;i<hats.size();++i) {
            const auto previous=hats[i];
            hats[i] = i<hatCount && pov[i]<36000 ? 1+((pov[i]+2250)/4500)%8 : 0;
            if (hats[i] && !previous) record(fresh,cardinal(i,pov[i]));
        }
        if (fresh) {
            ++presses;
            lastControl=fresh<=144 ? fresh : 0;
        }
    }

    bool sameReading(const MonitorFrame& b) const {
        return status==b.status && presses==b.presses && raw==b.raw && held==b.held && lastButton==b.lastButton &&
               hats==b.hats && hatCount==b.hatCount;
    }
};

} // namespace f355::wheel
