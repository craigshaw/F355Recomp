// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "wheel.h"
#include <algorithm>
#include <string>
#include <vector>

namespace f355::wheel {
// The ID combines the DirectInput instance GUID with VID, PID and button
// count. Never use a display name or enumeration order to choose a motor.
inline bool validDeviceId(const std::wstring& id) {
    return id.size()==44 && id.find_first_not_of(L"0123456789abcdef")==std::wstring::npos;
}

struct Selection {
    std::wstring id; // Empty retains the pre-launcher wheel.ini behaviour.
    bool enabled = false, feedback = false;
    bool operator==(const Selection& b) const {
        return id==b.id && enabled==b.enabled && feedback==b.feedback;
    }
};

inline bool dd1Mapping(const Profile& p) {
    return p.vendor==0x0eb7 && p.product==6 && p.buttons==108 &&
        p.steeringAxis==0 && !p.invertSteering && p.throttleAxis==1 &&
        p.brakeAxis==5 && p.invertThrottle && p.invertBrake;
}

struct Device {
    std::wstring id, name;
    Profile mapping;
    Mode mode = Mode::precision;
    bool legacy = false, manualForce = false, usable = false, force = false;
    unsigned hats = 0;
    unsigned axes = 0; // DirectInput position objects, X through Slider 1.
    bool has(unsigned axis) const { return axis<8 && (axes & (1u<<axis)); }
    bool dd1() const { return mode==Mode::precision && dd1Mapping(mapping); }
    bool supportsFeedback() const {
        return usable && force && mode==Mode::precision && (manualForce || dd1());
    }
    bool feedbackEnabled(const Selection& selection) const {
        return supportsFeedback() && (selection.id.empty() ? legacy && manualForce :
            selection.enabled && selection.id==id && selection.feedback);
    }
    // A gamepad with three axes is still a gamepad. Only the verified
    // DD1 or a matching custom profile can override the device class.
    bool identify(unsigned vendor, unsigned product, unsigned buttons, bool drivingClass,
                  Mode customMode, const Profile& custom) {
        legacy = customMode!=Mode::off && custom.matches(vendor,product,buttons);
        if (legacy) {
            mapping = custom;
            mode = customMode;
        } else if (!mapping.matches(vendor,product,buttons)) {
            if (!drivingClass) return false;
            // Standard combined inputs only. Never guess the paddles or
            // motor direction on an unprofiled device.
            mapping.brakeAxis = 2;
            mapping.down = mapping.up = 0;
        }
        mapping.vendor = vendor;
        mapping.product = product;
        mapping.buttons = buttons;
        return true;
    }
};

struct Devices {
    std::vector<Device> list;
    bool failed = false;
    // Auxiliary controllers never appear as wheel bases or motor targets.
    std::vector<Device> inputs;

    const Device* source(const std::wstring& id) const {
        const Device* result=nullptr;
        for (auto& d : inputs) if (d.id==id) {
            if (result) return nullptr;
            result=&d;
        }
        return result;
    }

    // The DD1 exposes a second, 63-button DirectInput interface with the
    // same name. It has no Z axis and cannot use the generic XYZ layout.
    // Keep separate usable bases and any explicit custom mapping.
    void filterCompanions() {
        const bool found = std::any_of(list.begin(),list.end(),[](const Device& d) {
            return d.usable && d.mapping.vendor==0x0eb7 && d.mapping.product==6 && d.mapping.buttons==108;
        });
        if (found) list.erase(std::remove_if(list.begin(),list.end(),[](const Device& d) {
            return !d.usable && !d.legacy && d.mapping.vendor==0x0eb7 && d.mapping.product==6 && d.mapping.buttons==63;
        }),list.end());
    }

    // An unconfigured installation must not take over from the gamepad.
    // Only a unique legacy match may stand in for an explicit selection.
    const Device* selected(const Selection& choice) const {
        if (failed || (!choice.id.empty() && !choice.enabled)) return nullptr;
        const Device* found = nullptr;
        for (const auto& device : list) {
            if (choice.id.empty() ? !device.legacy : device.id!=choice.id) continue;
            if (found) return nullptr;
            found = &device;
        }
        return found && found->usable ? found : nullptr;
    }

    const Device* find(const std::wstring& id) const {
        for (const auto& device : list)
            if (device.id==id) return &device;
        return nullptr;
    }
};
} // namespace f355::wheel
