// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "wheel_devices.h"
#include <array>
#include <string_view>

namespace f355::wheel {

// An empty ID denotes the selected base. Axis 8 inherits its hardware
// preset, preserving existing settings without rewriting them on load.
struct AxisSource {
    std::wstring id;
    unsigned axis=8;
    bool invert=false;
    bool sameAxis(const AxisSource& b) const { return id==b.id && axis==b.axis; }
    bool operator==(const AxisSource& b) const { return sameAxis(b) && invert==b.invert; }
    static AxisSource preset(const Profile& p,int i) {
        return i==0 ? AxisSource{{},p.steeringAxis,p.invertSteering} :
               i==1 ? AxisSource{{},p.throttleAxis,p.invertThrottle} :
                      AxisSource{{},p.brakeAxis,p.invertBrake};
    }
    std::wstring encode() const {
        if (axis==8) return {};
        return std::to_wstring(axis)+(invert ? L"-" : L"+")+id;
    }
    static AxisSource decode(std::wstring_view value) {
        if (value.empty()) return {};
        if (value.size()>=2 && value[0]>=L'0' && value[0]<=L'7' &&
            (value[1]==L'+' || value[1]==L'-')) {
            std::wstring id(value.substr(2));
            if (id.empty() || validDeviceId(id)) return {id,unsigned(value[0]-L'0'),value[1]==L'-'};
        }
        return {{},9,false}; // Invalid explicit inputs must not silently drive a different axis.
    }
};

struct Sources {
    std::array<AxisSource,3> axes{};
    std::wstring buttons;
    bool operator==(const Sources& b) const { return axes==b.axes && buttons==b.buttons; }
    AxisSource get(const Profile& p,int i) const {
        return axes[i].axis==8 ? AxisSource::preset(p,i) : axes[i];
    }
    bool originalSteering(const Profile& p) const {
        return get(p,0)==AxisSource::preset(p,0);
    }
    // Only opposite directions of the same pedal axis can be shared.
    bool combined(const Profile& p) const {
        auto gas=get(p,1),brake=get(p,2);
        return gas.sameAxis(brake) && gas.invert!=brake.invert;
    }
    void set(const Profile& p,int i,const AxisSource& value) {
        axes[i]=value==AxisSource::preset(p,i) ? AxisSource{} : value;
    }
};

inline constexpr const wchar_t* sourceKeys[]{L"SteeringSource",L"ThrottleSource",L"BrakeSource"};
inline constexpr const wchar_t* axisNames[]{L"X",L"Y",L"Z",L"Rx",L"Ry",L"Rz",L"S0",L"S1",L"Default",L"Invalid"};

struct AxisFrame {
    std::array<std::int32_t,8> raw{};
    std::array<Axis,8> range{};
    unsigned present=0;
    std::uint64_t time=0;
    bool has(unsigned i) const { return i<8 && (present & (1u<<i)); }
    bool fresh(std::uint64_t now) const { return time && now>=time && now-time<=Feed::staleMs; }
    unsigned value(unsigned i,bool invert=false) const { return range[i].normalise(raw[i],invert); }
};

struct MappedAxes {
    input::State state{};
    std::array<std::int32_t,3> raw{};
    std::array<Axis,3> ranges{};
    std::uint64_t oldest=0;
};

// Resolve identities at acquisition, never in the sampling loop. A device
// supplying both pedals (or buttons too) gets just one reader.
struct SourcePlan {
    std::array<AxisSource,3> axes{};
    std::array<unsigned,3> from{};
    std::array<const Device*,4> devices{};
    unsigned count=0,buttons=0;
    bool split=false, ready=false;

    bool resolve(const Device& base,const Devices& inventory,const Sources& bindings) {
        *this={};
        devices[count++]=&base;
        auto locate=[&](const std::wstring& id) {
            if (id.empty()) return 0u;
            if (id==base.id || !validDeviceId(id)) return 4u;
            for (unsigned j=1;j<count;++j) if (devices[j]->id==id) return j;
            if (count>=devices.size()) return 4u;
            const auto* d=inventory.source(id);
            if (!d) return 4u;
            devices[count]=d;
            return count++;
        };
        split=bindings.combined(base.mapping);
        for (int i=0;i<3;++i) {
            axes[i]=bindings.get(base.mapping,i);
            const auto& a=axes[i];
            if (!i && !a.id.empty()) return false;
            const auto n=locate(a.id);
            from[i]=n;
            if (n>=count || !devices[n]->has(a.axis)) return false;
            if (i && axes[0].sameAxis(a)) return false;
        }
        if (!split && axes[1].sameAxis(axes[2])) return false;
        buttons=locate(bindings.buttons);
        ready=buttons<count && (!buttons || devices[buttons]->mapping.buttons || devices[buttons]->hats);
        return ready;
    }

    bool sample(const std::array<AxisFrame,4>& frames,std::uint64_t now,MappedAxes& out) const {
        out={};
        out.oldest=now;
        if (!ready) return false;
        for (unsigned i=0;i<count;++i) {
            if (!frames[i].fresh(now)) return false;
            out.oldest=std::min(out.oldest,frames[i].time);
        }
        unsigned v[3]{};
        for (int i=0;i<3;++i) {
            const auto& f=frames[from[i]];
            const unsigned a=axes[i].axis;
            if (!f.has(a)) return false;
            out.raw[i]=f.raw[a];
            out.ranges[i]=f.range[a];
            v[i]=f.value(a,axes[i].invert);
            if (split && i) v[i]=v[i]<=32768 ? 0 : unsigned((v[i]-32768)*65535ull/32767);
        }
        out.state={0,int(v[0])-32768,v[1],v[2]};
        return true;
    }
};

// Movement is compared in normalised travel, regardless of the USB range.
// Require a single clear excursion and return before proposing a binding.
struct Movement {
    struct Channel { AxisSource source; int rest=0, peak=0; };
    std::vector<Channel> channels;
    int selected=-1;
    bool ambiguous=false, returned=false;
    std::uint64_t since=0;
    void add(const std::wstring& id,const AxisFrame& f) {
        for (unsigned i=0;i<8;++i) if (f.has(i))
            channels.push_back({{id,i,false},int(f.value(i))});
    }
    template<class Read>
    void update(Read read,std::uint64_t now) {
        if (ambiguous || returned) return;
        int position=0;
        for (unsigned i=0;i<channels.size();++i) {
            auto& c=channels[i];
            const AxisFrame* f=read(c.source.id);
            if (!f || !f->has(c.source.axis)) { ambiguous=true; return; }
            const int delta=int(f->value(c.source.axis))-c.rest;
            if (std::abs(delta)>std::abs(c.peak)) c.peak=delta;
            if (std::abs(c.peak)<AxisCalibration::minTravel) continue;
            if (selected>=0 && selected!=int(i)) { ambiguous=true; return; }
            selected=int(i);
            position=delta;
        }
        if (selected<0 || std::abs(position)>RangeCapture::returnBand) since=0;
        else if (!since) since=now;
        else if (now-since>=RangeCapture::holdMs) returned=true;
    }
};
} // namespace f355::wheel
