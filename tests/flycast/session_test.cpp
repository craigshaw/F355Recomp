// SPDX-License-Identifier: GPL-2.0-or-later
// No Flycast include path. Exercise the same callbacks and V59 stream
// used by the native session without booting the renderer.
#include "../../src/runtime/app/events.h"
#include "../../src/runtime/app/snapshot_stream.h"
#include <array>
#include <stdexcept>

namespace {
using namespace f355;

void check(bool ok) {
    if (!ok) throw std::runtime_error("Session interface check failed");
}

template<class Operation>
void rejects(Operation operation) {
    try { operation(); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Accepted a malformed snapshot");
}

void notifications() {
    Events bus;
    std::vector<int> order;
    struct Listener {
        Events& bus;
        std::vector<int>& order;
        int id;
        static void receive(Event event, void* arg) {
            auto& self = *static_cast<Listener*>(arg);
            self.order.push_back(self.id);
            if (event == Event::Pause && self.id == 1) {
                self.bus.unlisten(event, receive, arg);
                self.bus.publish(Event::LoadState);
            }
        }
    } first{bus, order, 1}, second{bus, order, 2}, load{bus, order, 3};

    bus.listen(Event::Pause, Listener::receive, &second);
    bus.listen(Event::Pause, Listener::receive, &first);
    bus.listen(Event::Pause, Listener::receive, &second);
    bus.listen(Event::LoadState, Listener::receive, &load);
    bus.publish(Event::Pause);
    bus.publish(Event::Pause);
    bus.unlisten(Event::Pause, Listener::receive, &second);
    bus.publish(Event::Pause);
    check(order == std::vector<int>{1, 3, 2, 2});
}

void records() {
    using namespace snapshot;
    constexpr std::uint32_t words[]{0x01200008, 0x13579bdf};
    constexpr std::array<std::uint8_t, 17> expected{
        0x56, 3, 0, 0, 0, 0, 0, 1, 1, 8, 0, 0x20, 1, 0xdf, 0x9b, 0x57, 0x13
    };
    Writer measure;
    measure << true;
    measure.serialize(words, 2);
    check(measure.dryrun() && measure.size() == expected.size());

    auto bytes = expected;
    bytes.fill(0);
    Writer out(bytes.data(), bytes.size());
    out << true;
    out.serialize(words, 2);
    check(bytes == expected && out.size() == bytes.size());
    rejects([&] { out << false; });
    rejects([&] { out.skip(1); });
    rejects([&] { measure.serialize(words, SIZE_MAX / sizeof(*words) + 1); });
    check(bytes == expected && measure.size() == expected.size());

    Reader in(bytes.data(), bytes.size());
    bool flag = false;
    std::uint32_t copy[2]{};
    in >> flag;
    in.deserialize(copy, 2);
    check(in.size() == bytes.size() && flag && copy[0] == words[0] && copy[1] == words[1]);
    rejects([&] { in >> flag; });
    rejects([&] { in.skip(SIZE_MAX); });
    rejects([&] { in.deserialize(copy, SIZE_MAX / sizeof(*words) + 1); });
    rejects([&] { Reader missing(nullptr, bytes.size()); });
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        rejects([&] { Reader shortImage(bytes.data(), n); shortImage >> flag >> copy; });
        rejects([&] { Writer shortImage(bytes.data(), n); shortImage << flag << words; });
    }
    for (auto index : {0, 7, 8}) {
        bytes = expected;
        bytes[index] ^= 0xff;
        rejects([&] { Reader damaged(bytes.data(), bytes.size()); damaged >> flag; });
    }
}
} // namespace

int main() {
    notifications();
    records();
}
