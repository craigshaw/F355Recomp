// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../input/wheel_monitor.h"
#include "../input/wheel_preferences.h"
#include <map>

namespace f355::app::ui {

struct SourceEditor {
    using Source=wheel::AxisSource;
    using Frames=std::map<std::wstring,wheel::MonitorFrame>;
    enum Op { steering, throttle, brake, buttons, overview, close, previous, next, axisPrev, axisNext,
              detect, invert, accept, combine, cancel };
    int row=-1;
    Source choice;
    wheel::Movement movement;
    bool listening=false, detected=false;
    std::uint64_t started=0;

    bool active() const { return row>=0; }
    bool pending() const { return active() && row<overview; }
    static const wheel::AxisFrame* reading(const Frames& frames,const std::wstring& id) {
        auto it=frames.find(id);
        if (it==frames.end() || it->second.status!=wheel::MonitorFrame::Status::live) return nullptr;
        return &it->second.axes;
    }
    static std::wstring name(const wheel::Devices& devices,const wheel::Device& base,const std::wstring& id) {
        const auto* device=id.empty() ? &base : devices.source(id);
        if (!device) return L"Disconnected";
        const bool duplicate=std::any_of(devices.inputs.begin(),devices.inputs.end(),[&](const auto& other) {
            return other.id!=device->id && other.name==device->name;
        });
        return duplicate ? device->id.substr(0,8)+L"   "+device->name : device->name;
    }
    bool available(const Frames& frames) const {
        auto f=reading(frames,choice.id);
        return f && (row==buttons || f->has(choice.axis));
    }
    static wheel::RimButtons defaults(const wheel::Device& base,const wheel::Sources& sources) {
        return sources.buttons.empty() ? wheel::RimButtons::defaults(base.mapping,base.hats) : wheel::RimButtons{};
    }
    void listen() {
        movement={};
        started=0;
        listening=true;
        detected=false;
    }
    void tick(const Frames& frames,std::uint64_t now) {
        if (!listening) return;
        if (!started) started=now;
        if (now-started<250) return; // Let newly acquired drivers settle.
        if (movement.channels.empty()) {
            for (const auto& entry : frames) {
                if (row==steering && !entry.first.empty()) continue;
                if (auto f=reading(frames,entry.first)) movement.add(entry.first,*f);
            }
            return;
        }
        movement.update([&](const auto& id){return reading(frames,id);},now);
        if (movement.ambiguous) listening=false;
        else if (movement.returned) {
            const auto& ch=movement.channels[movement.selected];
            choice=ch.source;
            choice.invert=ch.peak<0;
            listening=false;
            detected=true;
        }
    }
    int conflict(const wheel::Sources& bindings,const wheel::Profile& p) const {
        if (row<0 || row>=buttons) return -1;
        for (int i=0;i<3;++i)
            if (i!=row && bindings.get(p,i).sameAxis(choice)) return i;
        return -1;
    }
    bool shared(const wheel::Sources& bindings,const wheel::Profile& p) const {
        return row>0 && row<buttons && conflict(bindings,p)>0 && choice.invert!=bindings.get(p,3-row).invert;
    }
    bool canUse(const Frames& frames,const wheel::Sources& bindings,const wheel::Profile& p) const {
        if (!pending() || listening || !available(frames) || movement.ambiguous) return false;
        if (row==buttons) return true;
        int other=conflict(bindings,p);
        if (other<0 || shared(bindings,p)) return true;
        auto old=bindings.get(p,row);
        return !old.sameAxis(choice) && (other!=0 || old.id.empty()) && !bindings.combined(p);
    }
    void command(int op,const wheel::Device& base,const wheel::Devices& devices,
                 const Frames& frames,wheel::Preferences& prefs) {
        auto& bindings=prefs.sources;
        const auto& p=base.mapping;
        if (op==close || op==cancel || op==overview) {
            *this={};
            if (op!=close) row=overview;
            return;
        }
        if (op>=0 && op<=buttons) {
            *this={};
            row=op;
            if (op==buttons) choice.id=bindings.buttons;
            else {
                choice=bindings.get(p,row);
                listen();
            }
            return;
        }
        if (!pending()) return;
        if (op==accept || op==combine) {
            if (!canUse(frames,bindings,p)) return;
            if (row==buttons) bindings.buttons=choice.id;
            else {
                const auto old=bindings.get(p,row);
                const int other=conflict(bindings,p);
                const bool split=bindings.combined(p);
                if (op==combine && !shared(bindings,p)) return;
                if (op==accept && other>=0) {
                    if (old.sameAxis(choice) || split || (other==0 && !old.id.empty())) return;
                    bindings.set(p,other,old);
                    prefs.calibration.axes[other]={};
                }
                if (!(old==choice)) prefs.calibration.axes[row]={};
                bindings.set(p,row,choice);
                if (split!=bindings.combined(p)) {
                    prefs.calibration.axes[1]={};
                    prefs.calibration.axes[2]={};
                }
            }
            *this={};
            row=overview;
            return;
        }
        if (op==detect && !listening) return listen();
        listening=detected=false;
        movement={};
        if (op==detect) return;
        if (op==invert) { choice.invert=!choice.invert; return; }
        auto cycle=[](const auto& items,const auto& selected,int step) {
            auto pos=std::find(items.begin(),items.end(),selected);
            const int n=int(items.size());
            return items[pos==items.end() ? 0 : (int(pos-items.begin())+step+n)%n];
        };
        if (op==previous || op==next) {
            std::vector<std::wstring> ids{L""};
            for (const auto& d : devices.inputs)
                if (d.id!=base.id && (row==buttons ? d.hats || d.mapping.buttons : d.axes!=0)) ids.push_back(d.id);
            choice.id=cycle(ids,choice.id,op==previous ? -1 : 1);
            if (row==buttons) return;
        }
        const auto* d=choice.id.empty() ? &base : devices.source(choice.id);
        if (!d) return;
        std::vector<unsigned> axes;
        for (unsigned i=0;i<8;++i) if (d->has(i)) axes.push_back(i);
        if (!axes.empty()) choice.axis=cycle(axes,choice.axis,op==axisPrev ? -1 : op==axisNext ? 1 : 0);
    }
};
} // namespace f355::app::ui
