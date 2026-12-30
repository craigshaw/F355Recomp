// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../input/controller.h"
#include "../input/wheel_devices.h"
#include "rim_editor.h"
#include "source_editor.h"
#include <vector>

namespace f355::app::ui {
enum class WheelTab { device, steering, pedals, buttons, feedback };

struct WheelPanel {
    wheel::Devices devices;
    std::wstring preview;
    bool scanned = false;
    WheelTab tab = WheelTab::device;
    wheel::MonitorFrame frame;
    RimEditor rim;
    SourceEditor source;
    SourceEditor::Frames readings;

    wheel::MonitorFrame merge(const wheel::Device& base, const wheel::Sources& bindings) const {
        using Status=wheel::MonitorFrame::Status;
        wheel::SourcePlan plan;
        if (!plan.resolve(base,devices,bindings)) return {Status::unavailable};
        std::array<wheel::AxisFrame,4> samples{};
        std::uint64_t now=0;
        wheel::MonitorFrame result;
        for (unsigned i=0;i<plan.count;++i) {
            const auto it=readings.find(i ? plan.devices[i]->id : L"");
            if (it==readings.end()) return {};
            if (it->second.status!=Status::live) return {it->second.status};
            if (i==plan.buttons) result=it->second;
            samples[i]=it->second.axes;
            now=std::max(now,samples[i].time);
        }
        wheel::MappedAxes merged;
        if (!plan.sample(samples,now,merged)) return {Status::unavailable};
        result.mapped=merged.state;
        result.raw=merged.raw;
        result.ranges=merged.ranges;
        return result;
    }
    int editing = -1;
    wheel::RangeCapture range;
    bool rangeSet = false;

    void edit(int axis = -1) {
        rim = {};
        source = {};
        editing = axis;
        range = {};
        rangeSet = false;
    }
    void sample(const wheel::MonitorFrame& reading, std::uint64_t now) {
        frame = reading;
        if (source.active()) { source.tick(readings,now); return; }
        if (frame.status!=wheel::MonitorFrame::Status::live) edit();
        if (editing<0) return;
        if (wheel::Feed::placeholder(frame.mapped)) range = {};
        else range.sample(wheel::Calibration::position(frame.mapped,editing),now);
    }

    bool monitoring() const {
        return source.active() || tab==WheelTab::steering || tab==WheelTab::pedals || tab==WheelTab::buttons;
    }
    static int tabCount(const wheel::Device& device, bool active) {
        if (!device.usable) return 1;
        return 1 + (wheel::validDeviceId(device.id) ? 3 : 0) + int(active && device.supportsFeedback());
    }

    bool available() const { return !devices.failed && !devices.list.empty(); }
    const wheel::Device* shown(const wheel::Selection& choice) const {
        if (!available()) return nullptr;
        if (const auto* d = devices.find(preview)) return d;
        if (const auto* d = devices.find(choice.id)) return d;
        if (const auto* d = devices.selected(choice)) return d;
        return &devices.list.front();
    }
    void browse(const wheel::Selection& choice, int step) {
        const auto* d = shown(choice);
        if (!d) return;
        const int count = int(devices.list.size()), i = int(d-devices.list.data());
        preview = devices.list[(i+count+step)%count].id;
        tab = WheelTab::device;
    }
};

struct Controls {
    WheelPanel wheelPanel;
    enum Page { gamepad, keyboard, mapping, advanced };
    enum Field { steering, throttle, brake, confirm, cancel, x, y, start, lookBehind, lookLeft, lookRight, device };
    Page page = gamepad;
    int dropdown = -1, returnFocus = 0, parentFocus = 0;
    bool testing = false;
    input::Gamepads devices;

    int selected(const input::Gamepad& pad, int field) const {
        switch (field) {
        case device: return pad.slot;
        case steering: return pad.rightStick;
        case throttle: return pad.swapTriggers;
        case brake: return !pad.swapTriggers;
        default: return pad.buttons.at(field-confirm);
        }
    }
    std::vector<int> options(const input::Gamepad& pad, int field) const {
        if (field == device) {
            std::vector<int> slots{0};
            for (int i=1; i<=4; ++i)
                if (devices.connected[i-1] || i == pad.slot) slots.push_back(i);
            return slots;
        }
        if (field <= brake) return {0,1};
        return {0,1,2,3,4,5,6,7,8};
    }
    int open(const input::Gamepad& pad, int field, int focus) {
        dropdown = field;
        returnFocus = focus;
        const auto rows = options(pad,field);
        for (size_t i=0; i<rows.size(); ++i)
            if (rows[i] == selected(pad,field)) return int(i);
        return 0;
    }
    void choose(input::Gamepad& pad, int value) {
        switch (dropdown) {
        case device: pad.slot = value; break;
        case steering: pad.rightStick = value != 0; break;
        case throttle: pad.swapTriggers = value != 0; break;
        case brake: pad.swapTriggers = value == 0; break;
        default: pad.bind(dropdown-confirm,value); break;
        }
        dropdown = -1;
    }
};
} // namespace f355::app::ui
