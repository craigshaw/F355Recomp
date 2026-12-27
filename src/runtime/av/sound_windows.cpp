// SPDX-License-Identifier: GPL-2.0-or-later
#include "types.h"
#include "oslib/virtmem.h"
#include <windows.h>

namespace virtmem {
// The pinned x64 AICA ARM and DSP emitters need a writable code arena
// within relative-call range. Keep the win_vmem.cpp allocation contract.
bool prepare_jit_block(void*, size_t bytes, void** result) {
    constexpr uintptr_t step = 1_MB;
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) & ~(step - 1);
    for (uintptr_t delta = step; delta < 1800_MB; delta += step) {
        for (auto address : {base + delta, base - delta}) {
            if (address < step || (address < base && base - address != delta)) continue;
            void* p = VirtualAlloc(reinterpret_cast<void*>(address), bytes,
                                   MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
            if (p) {
                *result = p;
                return true;
            }
        }
    }
    return false;
}
void release_jit_block(void* p, size_t) { VirtualFree(p, 0, MEM_RELEASE); }
void jit_set_exec(void*, size_t, bool) {} // Single desktop mapping.
} // namespace virtmem
