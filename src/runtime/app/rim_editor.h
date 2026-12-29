// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "../input/wheel_monitor.h"

namespace f355::app::ui {

// A capture, confirmation or partially typed name lives only in the
// dialog. Completed edits belong to Settings' per-device draft.
struct RimEditor {
    using Buttons = wheel::RimButtons;
    using Rims = wheel::Rims;
    enum Mode { mapping, test, listen, conflict, create, rename, remove, reset };
    enum Operation { previous=Buttons::slots, next, add, changeName, erase, defaults, inspect,
                     accept, clear, cancel };
    Mode mode = mapping;
    int slot = -1;
    unsigned candidate = 0;
    std::uint64_t seen = 0;
    std::wstring name;
    bool replace = false, ambiguous = false;

    bool naming() const { return mode==create || mode==rename; }
    bool pending() const { return mode!=mapping && mode!=test; }
    void type(wchar_t ch) {
        if (!naming()) return;
        if (ch==L'\b') {
            if (replace) name.clear();
            else if (!name.empty()) name.pop_back();
        } else {
            if (!Rims::printable(ch) || (ch==L' ' && (name.empty() || replace))) return;
            if (replace) name.clear();
            if (name.size()<Rims::maxName) name+=ch;
        }
        replace=false;
    }
    void command(int op, Rims& rims, const Buttons& base, std::uint64_t serial) {
        if (op==cancel) { *this={}; return; }
        if (op==clear && mode==listen) {
            rims.edit(base).buttons.assign(slot,0);
            *this={};
            return;
        }
        if (op==accept) {
            if (naming() && !rims.saveName(name,mode==create,base)) return;
            if (mode==remove) rims.remove();
            if (mode==reset) rims.edit(base).buttons=base;
            if (mode==conflict) rims.edit(base).buttons.assign(slot,candidate);
            *this={};
            return;
        }
        if (mode!=mapping) return;
        if (op>=0 && op<Buttons::slots) {
            slot=op;
            seen=serial;
            mode=listen;
        } else if (op==previous || op==next) rims.cycle(op==next ? 1 : -1);
        else if (op==inspect) mode=test;
        else if (op==defaults) mode=reset;
        else if (op==add && rims.size()<Rims::maxCount) mode=create;
        else if (op==erase && rims.size()>1) mode=remove;
        else if (op==changeName) {
            mode=rename;
            name=rims.name();
            replace=true;
        }
    }
    bool capture(const wheel::MonitorFrame& frame, Rims& rims, const Buttons& base) {
        if (mode!=listen || frame.status!=wheel::MonitorFrame::Status::live || frame.presses==seen)
            return false;
        ambiguous=frame.presses!=seen+1 || !frame.lastControl;
        seen=frame.presses;
        if (ambiguous) return false;
        candidate=frame.lastControl;
        if (rims.buttons(base).conflict(slot,candidate)>=0) mode=conflict;
        else {
            if (rims.buttons(base).codes[slot]!=candidate) rims.edit(base).buttons.assign(slot,candidate);
            *this={};
        }
        return true;
    }
};
} // namespace f355::app::ui
