// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "wheel_rims.h"
#include "wheel_sources.h"
#include <string>
#include <string_view>

namespace f355::wheel {
// Accept only whole percentages in canonical decimal form.
inline int percent(std::wstring_view text, int fallback) {
    if (text.empty() || text.size()>3 || (text.size()>1 && text.front()==L'0')) return fallback;
    int value = 0;
    for (auto c : text) {
        if (c<L'0' || c>L'9') return fallback;
        value = 10*value + int(c-L'0');
    }
    return value<=100 ? value : fallback;
}

namespace force {
struct Mix {
    int road = 50, kerb = 50, impact = 50, damping = 20;
    bool valid() const {
        return road>=0 && road<=100 && kerb>=0 && kerb<=100
            && impact>=0 && impact<=100 && damping>=0 && damping<=100;
    }
};
}

inline constexpr const wchar_t* calibrationKeys[]{
    L"SteeringCalibration",L"ThrottleCalibration",L"BrakeCalibration"
};

inline std::wstring encodeAxis(const AxisCalibration& a) {
    return std::to_wstring(a.low)+L","+std::to_wstring(a.centre)+L","+std::to_wstring(a.high)+L","+
           std::to_wstring(a.inner)+L","+std::to_wstring(a.outer)+L","+(a.reverse ? L"1" : L"0");
}

// A missing or damaged setting resets just this axis to the profile defaults.
inline AxisCalibration decodeAxis(std::wstring_view text, bool steering) {
    int fields[6]{};
    for (int i=0;i<6;++i) {
        const auto end = text.find(L',');
        if ((end==text.npos)!=(i==5)) return {};
        const auto part = text.substr(0,end);
        if (part.empty() || part.size()>5 || (part.size()>1 && part.front()==L'0')) return {};
        for (auto c : part) {
            if (c<L'0' || c>L'9') return {};
            fields[i] = fields[i]*10 + int(c-L'0');
        }
        if (i<5) text.remove_prefix(end+1);
    }
    AxisCalibration a{fields[0],fields[1],fields[2],fields[3],fields[4],fields[5]==1};
    return fields[5]<=1 && a.valid(steering) ? a : AxisCalibration{};
}

// Shared by the launcher and the live tuning controls. Device selection,
// output permission, direction and limit belong to the hardware profile.
struct Preferences {
    int gain = 5;
    force::Mix mix;
    bool overlay = true;
    Calibration calibration{};
    Rims rims{};
    Sources sources{};

    bool operator==(const Preferences& b) const {
        return gain==b.gain && mix.road==b.mix.road && mix.kerb==b.mix.kerb &&
            mix.impact==b.mix.impact && mix.damping==b.mix.damping && overlay==b.overlay &&
            calibration==b.calibration && rims==b.rims && sources==b.sources;
    }
};
} // namespace f355::wheel
