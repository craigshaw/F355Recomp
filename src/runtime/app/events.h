// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <mutex>
#include <utility>
#include <vector>

namespace f355 {
enum class Event { Start, Resume, VBlank, Pause, LoadState, Terminate };

// The presentation thread controls the session. Audio registers listeners
// on the worker and the video timing callback publishes VBlank there.
class Events {
    using Callback = void (*)(Event, void*);
    using List = std::vector<std::pair<Callback, void*>>;
    std::array<List, std::size_t(Event::Terminate) + 1> listeners;
    std::mutex mutex;

    void update(Event event, Callback callback, void* param, bool attach) {
        const std::lock_guard<std::mutex> lock(mutex);
        auto& list = listeners[std::size_t(event)];
        const auto key = std::make_pair(callback, param);
        list.erase(std::remove(list.begin(), list.end(), key), list.end());
        if (attach) list.push_back(key);
    }
public:
    void listen(Event event, Callback callback, void* param = nullptr) {
        update(event, callback, param, true);
    }
    void unlisten(Event event, Callback callback, void* param = nullptr) {
        update(event, callback, param, false);
    }
    void publish(Event event) {
        List pending;
        {
            const std::lock_guard<std::mutex> lock(mutex);
            pending = listeners[std::size_t(event)];
        }
        // A callback can unregister itself or trigger another notification.
        for (const auto& [callback, param] : pending) callback(event, param);
    }
};

inline Events& events() {
    static Events bus;
    return bus;
}
} // namespace f355
