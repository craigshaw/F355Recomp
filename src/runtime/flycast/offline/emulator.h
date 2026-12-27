// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// The renderer, graphics context and audio stream only subscribe to events.
// Session control and event publication belong to F355.
#include "types.h"
#include "stdclass.h"
#include "../../app/events.h"

using Event = f355::Event;
struct EventManager {
    using Callback = void (*)(Event, void*);
    static void listen(Event event, Callback callback, void* param = nullptr) {
        f355::events().listen(event, callback, param);
    }
    static void unlisten(Event event, Callback callback, void* param = nullptr) {
        f355::events().unlisten(event, callback, param);
    }
};
