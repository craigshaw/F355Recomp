// SPDX-License-Identifier: GPL-2.0-or-later
// This executable links the production application, all generated objects and
// the whole machine. Substitute either backend or both at link time.
#include "../../src/runtime/av/display.h"
#include "../../src/runtime/app/events.h"
#include "../../src/runtime/app/session.h"
#include "../../src/runtime/av/graphics.h"
#include "../../src/runtime/av/sound.h"
#include "../../src/runtime/machine/clock.h"
#include "../../src/runtime/machine/records.h"
#include "../../src/runtime/flycast/debug/f355_machine.h"
#include "../../src/runtime/flycast/debug/f355_snapshot.h"
#include "../../src/runtime/flycast/debug/f355_executor.h"
#include "../../src/runtime/flycast/debug/f355_static.h"
#include "../../src/runtime/machine/holly.h"
#include "../../src/runtime/machine/memory.h"
#include "../../src/runtime/flycast/debug/f355_device_bus.h"
#include "../../src/runtime/flycast/debug/f355_audio_registers.h"
#include "../../src/runtime/flycast/debug/f355_menu.h"
#include "../../src/runtime/input/replay.h"
#ifdef F355_REAL_GRAPHICS
#include "../../src/runtime/presentation/cockpit.h"
#endif
#include <cstdio>
#include <functional>

namespace {
std::vector<f355::Event> eventsSeen;
std::promise<void> boundary;
int timer() {
    return sh4_sched_register(0, [](int, int, int, void*) { return 0; });
}
#define check(ok) do { if (!(ok)) throw std::runtime_error("F355 machine check failed: " #ok); } while (false)
}

#ifndef F355_REAL_GRAPHICS
namespace f355::display {
void* nativeWindow() { return nullptr; }
bool fullscreen() { throw std::logic_error("Unexpected interactive settings"); }
bool apply(const app::Desktop&) { throw std::logic_error("Unexpected display change"); }
void open(const app::Desktop&, const app::SessionPaths&, bool test) { check(test); }
void begin() {}
bool pump() {
    const auto stopped = boundary.get_future().wait_for(std::chrono::seconds(10));
    check(stopped == std::future_status::ready && f355static::ready());
    return false;
}
void present() { throw std::logic_error("Unexpected frame"); }
void counter(bool) {}
void close() {}
}
namespace f355menu {
void onRenderThread(std::function<void(bool)> task) { task(false); }
}
namespace f355::graphics {
void aspect(presentation::View, int) {}
static std::vector<Byte> pixels;
static bool dirty;
static int end, blank;
void content(const char*, const std::string& id) { check(!id.empty()); }
void clearContent() {}
void allocate() { pixels.resize(VRAM_SIZE); }
void release() { pixels.clear(); }
Byte* ram() { return pixels.data(); }
void init() {
    end = timer();
    blank = sh4_sched_register(0, [](int, int, int, void*) {
        execution::stop();
        boundary.set_value();
        return 0;
    });
}
void reset(bool) { sh4_sched_request(blank, 4480); }
void term() { sh4_sched_unregister(end); sh4_sched_unregister(blank); }
bool render() { return false; }
void cancelWait() {}
bool frame(std::vector<Byte>&, int&, int&) { return false; }
void lcd(unsigned, Byte*) {}
void border(Word) {}
void notify(const char*, int) {}
Word read(Word) { return 0; }
void write(Word, Word) {}
Word readWindow(Word, unsigned, bool, bool) { throw std::logic_error("Unexpected VRAM read"); }
void writeWindow(Word, Word, unsigned, bool, bool) { throw std::logic_error("Unexpected VRAM write"); }
void queue(Word, const Byte*) { throw std::logic_error("Unexpected packet"); }
void packets(Word, const Byte*, Word) { throw std::logic_error("Unexpected DMA"); }
void vertices(const Byte*, Word) { throw std::logic_error("Unexpected vertices"); }
Watch framebuffer() { return {0, 0, dirty}; }
int endEvent() { return end; }
int blankEvent() { return blank; }
void save(Serializer& out) { out.serialize(ram(), pixels.size()); }
void load(Deserializer& in) { in.deserialize(ram(), pixels.size()); }
}
#endif

#ifndef F355_REAL_SOUND
namespace f355::sound {
void configure(void*, int) {}
u16 readChip(u32, bool) { return 0; }
void writeChip(u32, u16, bool) {}
void enableArm(bool) {}
static std::vector<u8> samples;
static int sample;
void allocate() { samples.resize(ARAM_SIZE); }
void release() { samples.clear(); }
u8* ram() { return samples.data(); }
void init() { sample = timer(); }
void reset(bool) {}
void term() { sh4_sched_unregister(sample); }
void startOutput() {}
void stopOutput() {}
void beep(int, int) {}
int sampleEvent() { return sample; }
void prepareLoad() {}
void save(Serializer& out) {
    out.serialize(ram(), samples.size());
    audio::saveRegisters(out);
}
void load(Deserializer& in) {
    in.deserialize(ram(), samples.size());
    audio::loadRegisters(in);
}
} // namespace f355::sound
#endif

namespace {
using namespace f355;

void advance() {
    machine.registers().sh4_sched_next -= SH4_TIMESLICE;
    sh4_sched_tick(SH4_TIMESLICE);
}

void externalDma() {
    check(SB_G2APRO == 0x7f00 && !sb_ReadMem(SB_G2APRO_addr));
    sb_WriteMem(SB_G2APRO_addr, 0x4658ffff);
    check(SB_G2APRO == 0x7f00);
    sb_WriteMem(SB_G2APRO_addr, 0x4659c0cf);
    check(SB_G2APRO == 0x404f && !sb_ReadMem(SB_G2APRO_addr));
    constexpr u32 system = 0x0c400000, external = 0x009f0000;
    for (u32 channel = 0; channel < 3; ++channel) {
        const u32 base = SB_E1STAG_addr + channel * 32;
        const u32 irq = 1u << (16 + channel);
        for (u32 reverse : {0u, 1u}) {
            const u32 src = reverse ? external : system, dst = reverse ? system : external;
            for (u32 i = 0; i < 32; i += 4) {
                addrspace::write32(src + i, 1234 + i);
                addrspace::write32(dst + i, 0);
            }
            // Both words hit the actual CPU bus, with a segment alias.
            bus::write(0xa0000000 | base, (u64(system | 31) << 32) | external | 0xe000001f, 8);
            check(bus::read(base, 8) == ((u64(system) << 32) | external));
            sb_WriteMem(base + 8, 63 | (reverse << 31));
            sb_WriteMem(base + 12, reverse);
            sb_WriteMem(base + 20, 0);
            sb_WriteMem(base + 24, 1);
            sb_WriteMem(base + 20, 1);
            sb_WriteMem(base + 24, 0);
            check(!addrspace::read32(dst) && !(SB_ISTNRM & irq));
            sb_WriteMem(base + 24, 1);
            for (u32 i = 0; i < 32; i += 4) check(addrspace::read32(dst + i) == 1234 + i);
            check(sb_ReadMem(base) == external + 32 && sb_ReadMem(base + 4) == system + 32);
            check(!sb_ReadMem(base + 8) && !sb_ReadMem(base + 24));
            check(sb_ReadMem(base + 20) == 1 - reverse && (SB_ISTNRM & irq));
            sb_WriteMem(SB_ISTNRM_addr, irq);
            check(!(SB_ISTNRM & irq));
        }
    }
    std::puts("G2 protection and three bidirectional DMA channels passed");
}

#ifdef F355_REAL_GRAPHICS
// Exercise the real SPG with no host window. At reset scanline 21 starts
// Maple. Its sample belongs to the preceding frame, before the scanout
// fingerprint is published and VBlank listeners run.
void scanout() {
    input::liveReplay.start(true);
    input::Replay expected;
    expected.start(true);
    constexpr u32 list = 0x0c401000;
    addrspace::write32(list, 0x80000300); // one bus reset, no response
    sb_WriteMem(SB_MDSTAR_addr, list);
    sb_WriteMem(SB_MDEN_addr, 1);
    sb_WriteMem(SB_MDTSEL_addr, 1);
    unsigned blanks = 0;
    auto onBlank = +[](Event, void* context) {
        ++*static_cast<unsigned*>(context);
        check(f355menu::frameNumber() == 1 && input::liveReplay.frames() == 1);
    };
    events().listen(Event::VBlank, onBlank, &blanks);
    for (int i = 0; i < 20000 && !SB_MDST; ++i) advance();
    check(SB_MDST && (SB_ISTNRM & (1u << 4)) && !blanks && !input::liveReplay.frames());
    expected.sample(0, {}, sh4_sched_now64());
    for (int i = 0; i < 20000 && !blanks; ++i) advance();
    events().unlisten(Event::VBlank, onBlank, &blanks);
    expected.scanout(1, machine.registers().pc, sh4_sched_now64());
    check(blanks == 1 && !SB_MDST && (SB_ISTNRM & (1u << holly_MAPLE_DMA)));
    check(!input::liveReplay.failed() && input::liveReplay.fingerprint() == expected.fingerprint());
    std::puts("PowerVR scanout, Maple completion and replay ordering passed");
}
#endif

void roundTrip() {
    externalDma();
    constexpr u32 seconds = audio::clockRegisters + 4;
    check(!session.running());
    const auto pc = machine.registers().pc;
    const auto start = sh4_sched_now64();
#ifndef F355_REAL_SOUND
    check(pc == 0x8c00909a && start == 4928);
#endif
    // Cross the first real deadline in the slice after capture. Manually
    // requesting a tick here would mask a missing or late reset hook.
    check(sh4_sched_is_scheduled(audio::clockSlot));
    for (u64 i = start; i + SH4_TIMESLICE <= SH4_MAIN_CLOCK; i += SH4_TIMESLICE) advance();
    const auto clock = sh4_sched_now64();
    check(clock <= SH4_MAIN_CLOCK && clock + SH4_TIMESLICE > SH4_MAIN_CLOCK);
    check(bus::read(seconds, 4) == 0);
    sh4_sched_request(sound::sampleEvent(), 2200);
    const auto image = snapshot::capture(64u << 20);
    advance();
    check(bus::read(seconds, 4) == 1);
    sb_WriteMem(SB_G2APRO_addr, 0x46590000);
    sb_WriteMem(SB_E2STAR_addr, 0);
    machine.registers().pc = 0;
    machine.ram()[32] ^= 1;
    sound::ram()[8] ^= 1;
    graphics::ram()[16] ^= 1;
    sh4_sched_request(sound::sampleEvent(), -1);
    snapshot::restore(image.data(), image.size());
    check(machine.registers().pc == pc);
    check(sh4_sched_now64() == clock);
    check(sh4_sched_is_scheduled(sound::sampleEvent()));
    check(!bus::read(seconds, 4) && SB_G2APRO == 0x404f && SB_E2STAR == 0x0c400020);
    auto result = snapshot::capture(64u << 20);
    auto mismatch = std::mismatch(result.begin(), result.end(), image.begin(), image.end());
    if (mismatch.first != result.end())
        throw std::runtime_error("Machine snapshot mismatch at byte " + std::to_string(mismatch.first - result.begin()));
    check(result.size() == image.size());
    advance();
    check(bus::read(seconds, 4) == 1);
    std::printf("Stopped at %08x after %llu cycles. First clock tick and restore passed.\n",
                pc, static_cast<unsigned long long>(start));
}

} // namespace

#ifndef F355_REAL_GRAPHICS
// The desktop joins the worker before releasing presentation resources.
void f355::display::end() { roundTrip(); }
#endif

int main(int argc, char** argv) {
    using namespace f355;
    try {
        check(argc == 2);
#if defined(F355_REAL_GRAPHICS) || defined(F355_REAL_SOUND)
        // Mixed tests use real device initialization, without presentation,
        // playback or guest execution. Supply a valid RAM PC for state loads.
        sound::configure(nullptr, 100);
        session.loadGame(argv[1]);
        machine.registers().pc = 0xac008300;
#ifdef F355_REAL_GRAPHICS
        // Exercise the actual installed USA mesh, including its back-references.
        // The renderer leaves the original cockpit in place on a mismatch.
        auto checkModel = [](const presentation::cockpit::Model& strips,
                             const unsigned (&expected)[presentation::cockpit::surfaces]) {
            unsigned counts[presentation::cockpit::surfaces]{};
            for (const auto& strip : strips) {
                ++counts[strip.surface];
                check(strip.corners.size() >= 3 && strip.corners.size() <= 32);
                for (const auto& v : strip.corners)
                    check(v.point.length() < 3 && std::isfinite(v.u) && std::isfinite(v.v));
            }
            for (unsigned i = 0; i < std::size(expected); ++i) check(counts[i] == expected[i]);
        };
        checkModel(presentation::cockpit::interior, {20, 18, 14, 17, 4, 2, 15, 14, 24, 1, 0, 0});
        checkModel(presentation::cockpit::sideInterior, {29, 18, 15, 20, 9, 2, 13, 46, 60, 2, 4, 19});
        externalDma();
        scanout();
#else
        roundTrip();
#endif
        session.term();
#else
        const std::vector<Event> expected{Event::Start, Event::Resume, Event::Pause,
                                          Event::LoadState, Event::Terminate};
        for (auto event : expected)
            events().listen(event, [](Event e, void*) { eventsSeen.push_back(e); });
        app::SessionPaths paths;
        paths.index = std::filesystem::u8path(argv[1]);
        app::runDesktop({}, paths, nullptr);
        check(eventsSeen == expected);
#endif
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
