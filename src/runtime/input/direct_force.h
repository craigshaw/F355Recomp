// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "force_output.h"
#include <dinput.h>
#include <wrl/client.h>
#include <ostream>

namespace f355::wheel::force {

struct GameEffectLimits {
    static constexpr bool allow(int value, unsigned us) {
        return value >= -Output::maxPeak && value <= Output::maxPeak && us == Output::durationUs;
    }
};

// Owned exclusively by the DirectInput reader thread. Use the same device,
// data format and axis as steering. The template also admits a fake driver.
template<class Device = IDirectInputDevice8W, class Effect = IDirectInputEffect, class Limits = GameEffectLimits>
class DirectForce {
    Device* device;
    HWND window;
    DWORD axis;
    std::ostream& log;
    Microsoft::WRL::ComPtr<Effect> effect;
    bool capable = false, switched = false, restore = false, acquired = false;
    LONG direction = DI_FFNOMINALMAX;
    DICONSTANTFORCE constant{};
    DWORD duration = Output::durationUs;

    DIEFFECT parameters() {
        DIEFFECT desc{sizeof(desc)};
        desc.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
        desc.dwDuration = duration;
        desc.dwGain = DI_FFNOMINALMAX;
        desc.dwTriggerButton = DIEB_NOTRIGGER;
        desc.cAxes = 1;
        desc.rgdwAxes = &axis;
        desc.rglDirection = &direction;
        desc.cbTypeSpecificParams = sizeof(constant);
        desc.lpvTypeSpecificParams = &constant;
        return desc;
    }
    bool property(DWORD state) {
        DIPROPDWORD value{{sizeof(value),sizeof(DIPROPHEADER),0,DIPH_DEVICE},state};
        return device->SetProperty(DIPROP_AUTOCENTER,&value.diph) == DI_OK;
    }
    bool failed(const char* operation, HRESULT hr) {
        log << "FFB " << operation << " failed " << hr << '\n';
        return false;
    }

public:
    DirectForce(Device* input, HWND hwnd, unsigned index, std::ostream& stream)
        : device(input), window(hwnd), axis(DWORD(index * sizeof(LONG))), log(stream) {}
    DirectForce(const DirectForce&) = delete;
    DirectForce& operator=(const DirectForce&) = delete;
    ~DirectForce() { close(false); }

    // Read-only preflight. Also available in the recording-only launcher.
    bool inspect() {
        DIDEVCAPS caps{sizeof(caps)};
        DIDEVICEOBJECTINSTANCEW object{sizeof(object)};
        DIEFFECTINFOW info{sizeof(info)};
        DIPROPDWORD centre{{sizeof(centre),sizeof(DIPROPHEADER),0,DIPH_DEVICE},0};
        const bool force = device->GetCapabilities(&caps) == DI_OK && (caps.dwFlags & DIDC_FORCEFEEDBACK);
        const bool actuator = device->GetObjectInfo(&object,axis,DIPH_BYOFFSET) == DI_OK
            && (object.dwType & DIDFT_AXIS) && (object.dwFlags & DIDOI_FFACTUATOR);
        const bool supported = device->GetEffectInfo(&info,GUID_ConstantForce) == DI_OK
            && (info.dwStaticParams & DIEP_DURATION) && (info.dwStaticParams & DIEP_TYPESPECIFICPARAMS);
        const bool readable = device->GetProperty(DIPROP_AUTOCENTER,&centre.diph) == DI_OK
            && (centre.dwData == DIPROPAUTOCENTER_ON || centre.dwData == DIPROPAUTOCENTER_OFF);
        log << "FFB device " << force << " axis offset " << axis << " actuator " << actuator
            << " finite constant " << supported << " static " << info.dwStaticParams
            << " dynamic " << info.dwDynamicParams << " autocentre "
            << (readable ? int(centre.dwData) : -1) << std::endl;
        capable = force && actuator && supported && readable;
        return capable;
    }

private:
    bool acquireExclusive() {
        auto hr = device->Unacquire();
        if (FAILED(hr)) return failed("release input",hr);
        switched = true;
        hr = device->SetCooperativeLevel(window,DISCL_FOREGROUND | DISCL_EXCLUSIVE);
        if (hr != DI_OK) return failed("exclusive",hr);
        DIPROPDWORD centre{{sizeof(centre),sizeof(DIPROPHEADER),0,DIPH_DEVICE},0};
        hr = device->GetProperty(DIPROP_AUTOCENTER,&centre.diph);
        if (hr != DI_OK || centre.dwData > 1) return failed("read autocentre",hr);
        restore = centre.dwData == DIPROPAUTOCENTER_ON;
        if (restore && !property(DIPROPAUTOCENTER_OFF)) return failed("disable autocentre",E_FAIL);
        hr = device->Acquire();
        if (hr != DI_OK) return failed("acquire",hr);
        acquired = true;
        return true;
    }

public:
    bool open(unsigned us = Output::durationUs) {
        if (!capable || effect || !Limits::allow(0,us)) return false;
        if (!acquired && (switched || !acquireExclusive())) return false;
        duration = us;
        constant.lMagnitude = 0;
        auto desc = parameters();
        auto hr = device->CreateEffect(GUID_ConstantForce,&desc,effect.GetAddressOf(),nullptr);
        if (hr != DI_OK || !effect) return failed("create",hr);
        // Verify what the driver reports before the first nonzero command.
        // Physical expiry still needs a supervised test on each device.
        DIEFFECT actual{sizeof(actual)};
        hr = effect->GetParameters(&actual,DIEP_DURATION);
        if (hr != DI_OK || actual.dwDuration != duration) return failed("duration",hr);
        return true;
    }

    // Read only. Never override a user gain, enable actuators or resume
    // paused effects. A stopped device is expected before the first pulse.
    bool pulseReady() {
        if (!switched || !effect) return false;
        DIPROPDWORD gain{{sizeof(gain),sizeof(DIPROPHEADER),0,DIPH_DEVICE},0};
        const HRESULT gainResult = device->GetProperty(DIPROP_FFGAIN,&gain.diph);
        DWORD state = 0;
        const HRESULT stateResult = device->GetForceFeedbackState(&state);
        constexpr DWORD blocked = DIGFFS_ACTUATORSOFF | DIGFFS_PAUSED | DIGFFS_POWEROFF
            | DIGFFS_SAFETYSWITCHOFF | DIGFFS_USERFFSWITCHOFF | DIGFFS_DEVICELOST;
        // The DD1 reports STOPPED alone while idle. DirectInput permits
        // omission of both actuator flags when the driver cannot report them.
        const bool idleOnly = state == DIGFFS_STOPPED;
        const bool ready = gainResult == DI_OK && gain.dwData > 0 && gain.dwData <= DI_FFNOMINALMAX
            && stateResult == DI_OK && (idleOnly || (state & DIGFFS_ACTUATORSON)) && !(state & blocked);
        log << "DD1 gain " << gain.dwData << " hr " << gainResult << " state " << state
            << " hr " << stateResult << " actuator_on " << !!(state & DIGFFS_ACTUATORSON)
            << " idle_only " << idleOnly << " ready " << ready << '\n';
        return ready;
    }

    int playing() {
        DWORD status = 0;
        if (!effect || effect->GetEffectStatus(&status) != DI_OK) return -1;
        return (status & DIEGES_PLAYING) ? 1 : 0;
    }

    bool send(int value) {
        if (!effect || !Limits::allow(value,duration)) return false;
        if (!value) return SUCCEEDED(effect->Stop());
        constant.lMagnitude = value;
        auto desc = parameters();
        const auto hr = effect->SetParameters(&desc,DIEP_TYPESPECIFICPARAMS | DIEP_DURATION | DIEP_START);
        // Truncation and skipped downloads are success codes too. Reject both.
        return hr == DI_OK || hr == DI_EFFECTRESTARTED || failed("renew",hr);
    }

    // The race can end long before the input reader. Remove all motor
    // output while keeping the acquired axes and buttons usable in menus.
    bool stopEffect() {
        bool ok = true;
        if (effect) {
            if (FAILED(effect->Stop())) ok = false;
            if (FAILED(effect->Unload())) ok = false;
            effect.Reset();
        }
        return ok;
    }

    // A reader that is going away never needs to reacquire the device.
    bool releaseReader() {
        if (!switched) return SUCCEEDED(device->Unacquire());
        return close(false);
    }

    bool close(bool resumeInput = true) {
        if (!switched) return true;
        bool ok = stopEffect();
        if (FAILED(device->Unacquire())) ok = false;
        if (restore && !property(DIPROPAUTOCENTER_ON)) ok = failed("restore autocentre",E_FAIL);
        restore = switched = acquired = false;
        if (!resumeInput) return ok;
        if (FAILED(device->SetCooperativeLevel(window,DISCL_FOREGROUND | DISCL_NONEXCLUSIVE)))
            return failed("restore input",E_FAIL);
        // The standalone tester resumes shared input between trials.
        device->Acquire();
        return ok;
    }
};

} // namespace f355::wheel::force
