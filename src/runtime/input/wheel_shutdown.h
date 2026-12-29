// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <windows.h>
#include <thread>

namespace f355::wheel {

// An exclusive input driver may synchronously message the owning HWND on
// release. Only service sent messages. Never dispatch queued input or
// re-enter the SDL event loop while tearing down the machine.
inline void joinReader(std::thread& reader) {
    if (!reader.joinable()) return;
    const HANDLE handle = reader.native_handle();
    while (MsgWaitForMultipleObjectsEx(1,&handle,INFINITE,QS_SENDMESSAGE,MWMO_INPUTAVAILABLE)
           == WAIT_OBJECT_0+1) {
        MSG message;
        PeekMessageW(&message,nullptr,0,0,PM_NOREMOVE | PM_QS_SENDMESSAGE);
    }
    reader.join();
}
} // namespace f355::wheel
