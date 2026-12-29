// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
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

// Shared by the launcher and the live tuning controls. Device selection,
// output permission, direction and limit belong to the hardware profile.
struct Preferences {
    int gain = 5;
    force::Mix mix;
    bool overlay = true;

    bool operator==(const Preferences& b) const {
        return gain==b.gain && mix.road==b.mix.road && mix.kerb==b.mix.kerb &&
            mix.impact==b.mix.impact && mix.damping==b.mix.damping && overlay==b.overlay;
    }
};
} // namespace f355::wheel
