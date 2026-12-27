// SPDX-License-Identifier: GPL-2.0-or-later
// Test runtime: canonical 16 MiB RAM, MMU off, explicit fault diagnostics.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

inline uint32_t sext(uint32_t value, unsigned bits) {
    const uint32_t sign=1u<<(bits-1), mask=(1u<<bits)-1;
    return ((value&mask)^sign)-sign;
}
inline int64_t signed32(uint32_t value) {
    return value < 0x80000000u ? int64_t(value) : int64_t(value)-0x100000000LL;
}
struct State {
    std::array<uint32_t,16> r{};
    std::array<uint32_t,8> bank{};
    std::array<uint32_t,16> fr{}, xf{};
    uint32_t pc=0, sr=0, pr=0, gbr=0, vbr=0, ssr=0, spc=0, sgr=0, dbr=0, fpul=0, fpscr=0, mach=0, macl=0;
    uint32_t t() const { return sr&1u; }
    void set_t(bool flag) { sr=(sr&~1u)|uint32_t(flag); }
    void load(const std::array<uint32_t,69>& a) {
        std::copy_n(a.begin(),16,r.begin()); std::copy_n(a.begin()+16,8,bank.begin());
        std::copy_n(a.begin()+24,16,fr.begin()); std::copy_n(a.begin()+40,16,xf.begin());
        pc=a[56]; sr=a[57]; pr=a[58]; gbr=a[59]; vbr=a[60]; ssr=a[61]; spc=a[62];
        sgr=a[63]; dbr=a[64]; fpul=a[65]; fpscr=a[66]; mach=a[67]; macl=a[68];
        if (sr & ~0x700083f3u) throw std::runtime_error("reserved SR bits");
    }
    std::array<uint32_t,69> save() const {
        std::array<uint32_t,69> a{};
        std::copy(r.begin(),r.end(),a.begin()); std::copy(bank.begin(),bank.end(),a.begin()+16);
        std::copy(fr.begin(),fr.end(),a.begin()+24); std::copy(xf.begin(),xf.end(),a.begin()+40);
        a[56]=pc; a[57]=sr; a[58]=pr; a[59]=gbr; a[60]=vbr; a[61]=ssr; a[62]=spc;
        a[63]=sgr; a[64]=dbr; a[65]=fpul; a[66]=fpscr; a[67]=mach; a[68]=macl;
        return a;
    }
};
struct Memory {
    static constexpr uint32_t size=16*1024*1024;
    std::vector<uint8_t> bytes=std::vector<uint8_t>(size);
    uint32_t code_start=0, code_end=0;
    std::vector<std::pair<uint32_t,uint32_t>> region_code;
    static uint32_t offset(uint32_t address, unsigned width) {
        if (width!=1 && width!=2 && width!=4) throw std::runtime_error("invalid access width");
        if (address & (width-1)) throw std::runtime_error("unaligned RAM access");
        const uint32_t physical=address&0x1fffffffu;
        if ((address>>29)>=6 || physical<0x0c000000u || physical>0x0d000000u-width)
            throw std::runtime_error("unsupported memory/device address");
        return physical-0x0c000000u;
    }
    uint32_t read(uint32_t address, unsigned width) const {
        const auto off=offset(address,width); uint32_t result=0;
        for (unsigned i=0;i<width;++i) result |= uint32_t(bytes[off+i])<<(8*i);
        return result;
    }
    void write(uint32_t address, uint32_t value, unsigned width) {
        const auto off=offset(address,width);
        if (off<code_end && off+width>code_start) throw std::runtime_error("self-modifying code is unsupported");
        for (const auto& span:region_code)
            if (off<span.second && off+width>span.first) throw std::runtime_error("write overlaps compiled region code");
        for (unsigned i=0;i<width;++i) bytes[off+i]=uint8_t(value>>(8*i));
    }
    void protect(uint32_t pc, uint32_t length) {
        code_start=offset(pc,2); code_end=code_start+length;
        if (code_end>size) throw std::runtime_error("code span outside RAM");
    }
    void unprotect() { code_start=code_end=0; }
    void protect_region(uint32_t pc,uint32_t length) {
        const auto begin=offset(pc,2);
        if (!length || length>size-begin) throw std::runtime_error("invalid region code span");
        region_code.emplace_back(begin,begin+length);
    }
    void check(uint32_t pc, uint16_t opcode) const {
        if (read(pc,2)!=opcode) throw std::runtime_error("compiled code bytes changed");
    }
};
