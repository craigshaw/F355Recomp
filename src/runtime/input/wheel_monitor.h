// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "wheel.h"
#include <array>
#include <bitset>

namespace f355::wheel {

// Display-only samples. Never advance Feed, consume shift edges or write
// settings while testing an unselected wheel in the launcher.
struct MonitorFrame {
    enum class Status { waiting, live, unavailable, paused };
    Status status = Status::waiting;
    input::State mapped{};
    std::array<std::int32_t,3> raw{};
    std::array<Axis,3> ranges{};
    std::bitset<128> held;
    unsigned lastButton = 0;
    std::array<unsigned,4> hats{}; // 0 at rest, 1..8 clockwise from up.
    unsigned hatCount = 0;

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
        for (unsigned i=0;i<held.size();++i) {
            const bool down = i<count && (buttons[i]&0x80);
            if (down && !held[i]) lastButton = i+1;
            held[i] = down;
        }
        // A complete press and release can occur between display frames.
        if (lastPress && lastPress<=count && lastPress<=held.size()) lastButton = lastPress;
        hatCount = std::min(4u,povCount);
        for (unsigned i=0;i<hats.size();++i)
            hats[i] = i<hatCount && pov[i]<36000 ? 1+((pov[i]+2250)/4500)%8 : 0;
    }

    bool sameReading(const MonitorFrame& b) const {
        return status==b.status && raw==b.raw && held==b.held && lastButton==b.lastButton &&
               hats==b.hats && hatCount==b.hatCount;
    }
};

} // namespace f355::wheel
