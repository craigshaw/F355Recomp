// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/flycast/debug/f355_fast_code.h"
#include <iostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

void check(bool ok) { if(!ok) throw std::runtime_error("region code guard mismatch"); }
template<std::size_t N> void probe(unsigned char* ram) {
    std::uint16_t expected[N];
    for(std::size_t i=0;i<N;++i) expected[i]=std::uint16_t(i*701+0xa537);
    std::memcpy(ram,expected,sizeof(expected));
    check(f355fast::codeMatches(ram,expected));
    // Every bit, including overlapping tails, must invalidate the whole region.
    for(std::size_t i=0;i<sizeof(expected);++i) for(unsigned bit=1;bit<256;bit<<=1) {
        ram[i]^=bit;check(!f355fast::codeMatches(ram,expected));ram[i]^=bit;
    }
    check(f355fast::codeMatches(ram,expected));
}
template<std::size_t N> void lengths(unsigned char* first,unsigned char* end) {
    for(unsigned offset=0;offset<16;++offset) probe<N>(first+offset);
    probe<N>(end-N*2);
    if constexpr(N>1) lengths<N-1>(first,end);
}
int main() {
#ifdef _WIN32
    SYSTEM_INFO info;GetSystemInfo(&info);const auto size=info.dwPageSize;
    auto* memory=static_cast<unsigned char*>(VirtualAlloc(nullptr,size*3,MEM_RESERVE,PAGE_NOACCESS));
    check(memory!=nullptr);
    auto* ram=static_cast<unsigned char*>(VirtualAlloc(memory+size,size,MEM_COMMIT,PAGE_READWRITE));
    check(ram!=nullptr);
    // Unreadable pages on both sides catch even harmless-looking overreads.
    lengths<34>(ram,ram+size);
    check(VirtualFree(memory,0,MEM_RELEASE)!=0);
#else
    unsigned char ram[4096];lengths<34>(ram,ram+sizeof(ram));
#endif
    std::cout << "All region lengths, byte alignments, changed bits and page edges passed\n";
}
