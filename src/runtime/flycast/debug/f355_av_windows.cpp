// SPDX-License-Identifier: GPL-2.0-or-later
// Windows services for the remaining AV backends. No SH-4 code cache,
// rollback page watcher or emulator-wide exception handler.
#include "types.h"
#include "oslib/virtmem.h"
#include "oslib/oslib.h"
#include "hw/mem/addrspace.h"
#include "rend/TexCache.h"
#include <windows.h>

namespace {
void* handler = nullptr;
LONG WINAPI textureWrite(EXCEPTION_POINTERS* info) {
    const auto& e = *info->ExceptionRecord;
    if (e.ExceptionCode != EXCEPTION_ACCESS_VIOLATION || e.NumberParameters < 2 ||
            e.ExceptionInformation[0] != 1)
        return EXCEPTION_CONTINUE_SEARCH;
    auto* p = reinterpret_cast<u8*>(e.ExceptionInformation[1]);
    if (addrspace::getVramOffset(p) == ~0u || !VramLockedWrite(p))
        return EXCEPTION_CONTINUE_SEARCH;
    return EXCEPTION_CONTINUE_EXECUTION;
}

bool protect(void* p, size_t bytes, DWORD flags) {
    DWORD previous;
    if (bytes && !VirtualProtect(p, bytes, flags, &previous))
        throw FlycastException("Cannot change F355 video memory protection");
    return true;
}
}

void os_InstallFaultHandler() {
    if (!handler) handler = AddVectoredExceptionHandler(1, textureWrite);
    if (!handler) throw FlycastException("Cannot monitor F355 video memory");
}
void os_UninstallFaultHandler() {
    if (handler) RemoveVectoredExceptionHandler(handler);
    handler = nullptr;
}

namespace virtmem {
bool region_lock(void* p, size_t size) { return protect(p, size, PAGE_READONLY); }
bool region_unlock(void* p, size_t size) { return protect(p, size, PAGE_READWRITE); }
} // namespace virtmem
