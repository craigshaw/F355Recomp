// SPDX-License-Identifier: GPL-2.0-or-later
#include "runtime.h"
#include <iostream>
#include <functional>
void require(bool ok) { if (!ok) throw std::runtime_error("runtime check failed"); }
void rejects(const std::function<void()>& action) {
    bool rejected=false;
    try { action(); } catch (const std::runtime_error&) { rejected=true; }
    require(rejected);
}
int main() {
    try {
        Memory m;
        m.write(0x8c000100,0x89abcdef,4);
        require(m.read(0xac000100,4)==0x89abcdef);
        m.unprotect();
        m.protect_region(0x8c000200,8);
        rejects([&]{ m.write(0xac000204,0,4); });
        m.write(0x8c000100,0x89abcdef,4);
        require(m.read(0x0c000100,1)==0xef);
        rejects([&]{ m.read(0x8c000101,2); });
        rejects([&]{ m.write(0xa05f8000,1,4); });
        rejects([&]{ m.read(0xec000100,4); });
        rejects([&]{ m.read(0x0d000000,1); });
        rejects([&]{ m.check(0x8c000100,0x0009); });
        m.protect(0x8c000100,4);
        rejects([&]{ m.write(0xac000100,0,1); });
        require(m.read(0xac000100,4)==0x89abcdef);
        require(sext(0x80,8)==0xffffff80 && sext(0x8000,16)==0xffff8000);
        require(signed32(0x80000000)==-2147483648LL);
        std::cout<<"runtime rejection/alias checks passed\n";
    } catch (const std::exception& e) { std::cerr<<e.what()<<"\n"; return 1; }
}
