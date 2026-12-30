// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "wheel.h"
#include <bitset>
#include <string>
#include <string_view>
#include <vector>

namespace f355::wheel {

// Numbers 1..128 match DirectInput's button labels. Each of the four
// hats then gets four cardinal slots, clockwise from up. Zero is unbound.
inline unsigned hatControl(unsigned hat, unsigned angle) {
    if (hat>=4 || angle>=36000) return 0;
    return 129 + 4*hat + ((angle+4500)/9000)%4;
}

struct RimButtons {
    enum Action { a, b, start, up, down, left, right, shiftUp, shiftDown, lookBehind, lookLeft, lookRight, count };
    static constexpr const char* labels[count]{"A","B","Start","Up","Down","Left","Right","ShiftUp","ShiftDown",
                                               "LookBehind","LookLeft","LookRight"};
    static constexpr unsigned keys[count]{
        input::A,input::B,input::Start,input::Up,input::Down,input::Left,input::Right,
        input::Up,input::Down,input::LookBehind,input::LookLeft,input::LookRight
    };
    // Type A reuses Up / Down. Keep the physical controls independent.
    static constexpr bool shift(Action a) { return a==shiftUp || a==shiftDown; }
    static constexpr bool active(Action a, bool driving) {
        return driving ? a!=up && a!=down : !shift(a) && a<lookBehind;
    }
    static constexpr int slots = count*2;
    static constexpr int primary(Action action) { return 2*action; }
    static constexpr int secondary(Action action) { return primary(action)+1; }
    static constexpr Action action(int slot) { return Action(slot/2); }
    std::array<unsigned,slots> codes{};
    bool operator==(const RimButtons& b) const { return codes==b.codes; }
    static RimButtons defaults(const Profile& p, unsigned hats) {
        RimButtons result;
        result.codes[primary(a)]=p.confirm;
        result.codes[primary(b)]=p.back;
        result.codes[primary(start)]=p.start;
        if (hats) {
            result.codes[primary(up)]=129;
            result.codes[primary(down)]=131;
            result.codes[primary(left)]=132;
            result.codes[primary(right)]=130;
        }
        result.codes[primary(shiftUp)]=p.up;
        result.codes[primary(shiftDown)]=p.down;
        return result;
    }
    int find(unsigned code) const {
        if (code)
            for (int i=0;i<slots;++i)
                if (codes[i]==code) return i;
        return -1;
    }
    int conflict(int slot, unsigned code) const {
        const int other = find(code);
        return other==slot ? -1 : other;
    }
    void assign(int slot, unsigned code) {
        const int other = conflict(slot,code);
        if (other>=0) codes[other]=codes[slot];
        codes[slot]=code;
    }
    bool valid() const {
        for (int i=0;i<slots;++i)
            if (codes[i]>144 || conflict(i,codes[i])>=0) return false;
        return true;
    }

    // v2 paired menu directions and paddles. Prefer hats for navigation,
    // then the original primary/secondary order when the type is the same.
    bool migrate(const std::array<unsigned,14>& old) {
        std::copy(old.begin(),old.end(),codes.begin());
        if (!valid()) return false;
        auto split=[&](Action direction, Action gear) {
            auto& menu=codes[primary(direction)];
            auto& paddle=codes[secondary(direction)];
            if (menu<=128 && paddle>128) std::swap(menu,paddle);
            if (!paddle && menu<=128) std::swap(menu,paddle);
            codes[primary(gear)]=paddle;
            paddle=0;
        };
        split(up,shiftUp);
        split(down,shiftDown);
        return true;
    }

    // First 4B.3 build stored five driving actions and seven menu actions.
    // Preserve the menu controls and add distinct Type A inputs as alternates.
    bool migrate(const std::array<unsigned,12>& old) {
        for (int i=0;i<12;++i) {
            if (old[i]>144) return false;
            for (int j=i<5 ? 0 : 5;j<i;++j)
                if (old[i] && old[i]==old[j]) return false;
        }
        for (int i=0;i<7;++i) codes[primary(Action(i))]=old[5+i];
        constexpr Action driving[]{shiftUp,shiftDown,b,a,start};
        for (int i=0;i<5;++i) {
            const auto dc=driving[i];
            if (!old[i] || find(old[i])>=0) continue;
            codes[codes[primary(dc)] ? secondary(dc) : primary(dc)]=old[i];
        }
        return true;
    }
};

struct Rim {
    std::wstring name;
    RimButtons buttons;
    bool operator==(const Rim& b) const { return name==b.name && buttons==b.buttons; }
};

// Leave old installations on the detected profile until the first edit.
// Names are values, never filenames, INI sections or keys.
struct Rims {
    static constexpr unsigned maxCount=16, maxName=24;
    std::vector<Rim> list;
    unsigned selected=0;

    bool operator==(const Rims& b) const { return selected==b.selected && list==b.list; }
    unsigned size() const { return list.empty() ? 1u : unsigned(list.size()); }
    std::wstring name() const { return list.empty() ? L"Default" : list[selected].name; }
    RimButtons buttons(const RimButtons& defaults) const {
        return list.empty() ? defaults : list[selected].buttons;
    }
    Rim& edit(const RimButtons& defaults) {
        if (list.empty()) list.push_back({L"Default",defaults});
        return list[selected];
    }
    void cycle(int step) { selected=(int(selected)+int(size())+step)%int(size()); }
    void remove() {
        if (list.size()<2) return;
        list.erase(list.begin()+selected);
        if (selected==list.size()) --selected;
    }
    static bool printable(wchar_t ch) {
        return ch>=32 && ch<127 && ch!=L',' && ch!=L'|' && ch!=L'"';
    }
    static bool sameName(std::wstring_view a, std::wstring_view b) {
        auto lower=[](wchar_t ch){return ch>=L'A' && ch<=L'Z' ? ch+32 : int(ch);};
        return a.size()==b.size() && std::equal(a.begin(),a.end(),b.begin(),
            [&](wchar_t x,wchar_t y){return lower(x)==lower(y);});
    }
    bool available(std::wstring_view text, bool creating) const {
        if (text.empty() || text.size()>maxName || text.front()==L' ' || text.back()==L' ' ||
            !std::all_of(text.begin(),text.end(),printable)) return false;
        if (list.empty()) return !creating || !sameName(text,L"Default");
        for (unsigned i=0;i<list.size();++i)
            if ((creating || i!=selected) && sameName(list[i].name,text)) return false;
        return true;
    }
    bool saveName(const std::wstring& text, bool creating, const RimButtons& defaults) {
        if ((creating && size()>=maxCount) || !available(text,creating)) return false;
        auto& current=edit(defaults);
        if (!creating) current.name=text;
        else {
            list.push_back({text,current.buttons});
            selected=unsigned(list.size()-1);
        }
        return true;
    }
    // A single bounded value keeps renames, deletions and the active index together.
    std::wstring encode() const {
        if (list.empty()) return {};
        auto value=L"v5:"+std::to_wstring(selected);
        for (const auto& r : list) {
            value+=L"|"+r.name;
            for (unsigned code : r.buttons.codes) value+=L","+std::to_wstring(code);
        }
        return value;
    }
    static Rims decode(std::wstring_view text) {
        Rims result;
        auto number=[&](unsigned& value) {
            const auto n=text.find_first_not_of(L"0123456789");
            const auto token=text.substr(0,n);
            if (token.empty() || token.size()>3 || (token.size()>1 && token[0]==L'0')) return false;
            value=0;
            for (auto c : token) value=value*10+unsigned(c-L'0');
            text.remove_prefix(token.size());
            return true;
        };
        const bool current=text.substr(0,3)==L"v5:";
        const bool rear=text.substr(0,3)==L"v4:";
        const bool separate=text.substr(0,3)==L"v3:";
        const bool paired=text.substr(0,3)==L"v2:";
        if (current || rear || separate || paired) text.remove_prefix(3);
        if (!number(result.selected)) return {};
        while (!text.empty()) {
            if (result.list.size()>=maxCount || text.front()!=L'|') return {};
            text.remove_prefix(1);
            const auto name=text.substr(0,text.find(L','));
            if (!result.available(name,!result.list.empty())) return {};
            text.remove_prefix(name.size());
            RimButtons layout;
            auto read=[&](auto& codes) {
                for (auto& code : codes) {
                    if (text.empty() || text.front()!=L',') return false;
                    text.remove_prefix(1);
                    if (!number(code)) return false;
                }
                return true;
            };
            if (current) {
                if (!read(layout.codes) || !layout.valid()) return {};
            } else if (rear) {
                std::array<unsigned,20> old{};
                if (!read(old)) return {};
                std::copy(old.begin(),old.end(),layout.codes.begin());
                if (!layout.valid()) return {};
            } else if (separate) {
                // v3 ends at Shift down. Leave both Look behind slots free.
                std::array<unsigned,18> old{};
                if (!read(old)) return {};
                std::copy(old.begin(),old.end(),layout.codes.begin());
                if (!layout.valid()) return {};
            } else if (paired) {
                std::array<unsigned,14> old{};
                if (!read(old) || !layout.migrate(old)) return {};
            } else {
                std::array<unsigned,12> old{};
                if (!read(old) || !layout.migrate(old)) return {};
            }
            result.list.push_back({std::wstring(name),layout});
        }
        if (result.selected>=result.list.size()) return {};
        return result;
    }
};

// A press belongs to the context where it started. On pause, resume or
// a profile change, require release before the same control can act again.
struct RimInput {
    std::bitset<145> held, blocked;
    std::array<unsigned,4> hats{};
    std::array<unsigned,RimButtons::slots> presses{};
    bool driving=false;

    void context(bool player, Feed& feed) {
        if (driving==player) return;
        driving=player;
        blocked=held;
        feed.discardButtons();
    }
    bool change(unsigned code, bool down, const RimButtons& layout, Feed& feed) {
        if (!code || code>=held.size() || held[code]==down) return false;
        held[code]=down;
        if (!down) { blocked.reset(code); return false; }
        const int i=layout.find(code);
        if (i<0 || !feed.ready) return false;
        const auto action=RimButtons::action(i);
        if (!RimButtons::active(action,driving)) return false;
        ++presses[i];
        const unsigned key=RimButtons::keys[action];
        if (driving) feed.press(key);
        else feed.pressed|=key;
        return RimButtons::shift(action);
    }
    bool hat(unsigned i, unsigned angle, const RimButtons& layout, Feed& feed) {
        const unsigned code=hatControl(i,angle);
        if (i>=hats.size() || hats[i]==code) return false;
        change(hats[i],false,layout,feed);
        hats[i]=code;
        return change(code,true,layout,feed);
    }
    unsigned buttons(const RimButtons& layout, bool ready) const {
        unsigned bits=0;
        for (int i=0;i<RimButtons::slots;++i) {
            const auto code=layout.codes[i];
            if (!code || !held[code] || (ready && blocked[code])) continue;
            const auto action=RimButtons::action(i);
            // Wait for neutral on acquisition. Once ready, only the edge
            // queue delivers shifts, even if a paddle stays held.
            if (ready && (!RimButtons::active(action,driving) || RimButtons::shift(action))) continue;
            bits|=RimButtons::keys[action];
        }
        return bits;
    }
};

} // namespace f355::wheel
