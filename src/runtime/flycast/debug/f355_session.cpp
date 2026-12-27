// SPDX-License-Identifier: GPL-2.0-or-later
// Fixed offline session. Preserve device order from the pinned Flycast
// emulator.cpp (Copyright 2021 flyinghead).
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../machine/memory.h"
#include "../../av/graphics.h"
#include "../../av/sound.h"
#include "f355_audio_registers.h"
#endif
#include "f355_session.h"
#include "f355_executor.h"
#ifdef F355_NATIVE_DEVICES
#include "../../app/events.h"
#endif
#include "f355_trace.h"
#include "f355_machine.h"
#ifndef F355_MACHINE
#include "audio/audiostream.h"
#include "hw/aica/aica_if.h"
#endif
#ifdef F355_NATIVE_DEVICES
#include "f355_firmware.h"
#include "f355_media.h"
#include "f355_accessories.h"
#include "f355_console.h"
#else
#ifndef F355_MACHINE
#include "hw/flashrom/nvmem.h"
#include "hw/maple/maple_cfg.h"
#include "hw/mem/mem_watch.h"
#endif
#endif
#ifndef F355_MACHINE
#include "hw/pvr/pvr.h"
#include "hw/pvr/Renderer_if.h"
#include "hw/sh4/sh4_mem.h"
#endif
#ifndef F355_NATIVE_DEVICES
namespace f355::console {
inline void init() { mem_Init(); }
inline void map() { mem_map_default(); }
inline void reset(bool hard) { mem_Reset(hard); }
inline void term() { mem_Term(); }
}
#endif
#ifndef F355_MACHINE
#include "hw/sh4/sh4_sched.h"
#endif
#ifndef F355_NATIVE_DEVICES
#include "imgread/common.h"
#endif
#include "f355_boot.h"
#ifndef F355_NATIVE_DEVICES
#include "cfg/option.h"
#ifndef F355_MACHINE
#include "rend/CustomTexture.h"
#endif
#endif
#include <algorithm>
#include <chrono>
#include <stdexcept>

#ifndef F355_MACHINE
settings_t settings;
#endif
#ifdef F355_NATIVE_DEVICES
using GameSession = f355::Session;
GameSession f355::session;
#else
using GameSession = Emulator;
Emulator emu;
int getGamePlatform(const std::string&) { return DC_PLATFORM_DREAMCAST; }
#endif

namespace {
namespace execution = f355::execution;
#ifdef F355_NATIVE_DEVICES
void notify(f355::Event event) { f355::events().publish(event); }
#else
void notify(Event event) { EventManager::event(event); }
#endif

void flushFlash() {
#ifdef F355_NATIVE_DEVICES
    f355::firmware::flush();
#else
    nvmem::saveFiles();
#endif
}

void requireSession(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
}

void GameSession::init() {
    if (state == Init) return;
    requireSession(state == Uninitialized, "F355 session already active");
#ifndef F355_MACHINE
    auto& p = settings.platform;
    p.system = DC_PLATFORM_DREAMCAST;
    p.ram_size = f355::cpu::mainRamSize;
    p.vram_size = 8_MB;
    p.aram_size = p.bios_size = 2_MB;
    p.flash_size = 128_KB;
    p.ram_mask = p.ram_size - 1;
    p.vram_mask = p.vram_size - 1;
    p.aram_mask = p.aram_size - 1;
#endif
    addrspace::initMappings();
#ifdef F355_NATIVE_DEVICES
    f355::offline::reserve(f355::offline::lid);
#else
    libGDR_init();
#endif
#ifdef F355_MACHINE
    graphics::init();
    audio::initClock();
    sound::init();
#else
    pvr::init();
    aica::init();
#endif
    f355::console::init();
    reios_init();
    execution::init();
    state = Init;
}

void GameSession::dc_reset(bool hard) {
#ifndef F355_NATIVE_DEVICES
    if (hard) {
        memwatch::unprotect();
        memwatch::reset();
    }
#endif
    sh4_sched_reset(hard);
#ifdef F355_MACHINE
    graphics::reset(hard);
    sound::reset(hard);
    audio::resetClock(hard);
#else
    pvr::reset(hard);
    aica::reset(hard);
#endif
    execution::reset();
    f355::console::reset(hard);
}

#ifndef F355_MACHINE
#ifdef F355_NATIVE_DEVICES
static void loadGameSpecificSettings() {
#else
void loadGameSpecificSettings() {
#endif
    auto& id = settings.content.gameId;
#ifdef F355_NATIVE_DEVICES
    id = f355LoadGameId();
#else
    reios_disk_id();
    id.assign(ip_meta.product_number, sizeof(ip_meta.product_number));
#endif
    id.erase(id.find_last_not_of(" \t\r\n") + 1);
#ifndef F355_NATIVE_DEVICES
    config::Settings::instance().setGameId(id);
    custom_texture.init();
#endif
}
#endif

#ifdef F355_NATIVE_DEVICES
void GameSession::loadGame(const char* path) {
#else
void GameSession::loadGame(const char* path, LoadProgress* progress) {
#endif
    requireSession(path && *path, "Missing F355 file index");
    init();
    try {
#ifndef F355_MACHINE
        settings.content.path = path;
        settings.content.fileName = "F355.files";
        settings.content.title = "F355 Challenge";
#endif
        f355::console::map();
        dc_reset(true);
#ifdef F355_NATIVE_DEVICES
        f355::media::mount(path);
#else
        requireSession(gdr::initDrive(path), "Cannot open F355 file index");
#endif
#ifdef F355_MACHINE
        auto id = f355LoadGameId();
        id.erase(id.find_last_not_of(" \t\r\n") + 1);
        graphics::content(path, id);
#else
        loadGameSpecificSettings();
#endif
#ifdef F355_NATIVE_DEVICES
        f355::firmware::start();
        f355::accessories::open();
#else
        nvmem::loadHle();
        mcfg_DestroyDevices();
        mcfg_CreateDevices();
#endif
        notify(Event::Start);
#ifndef F355_NATIVE_DEVICES
        if (progress) progress->progress = 1.f;
#endif
        state = Loaded;
    } catch (...) {
        state = Error;
        throw;
    }
}

void GameSession::requestReset() {
    resetRequested = true;
    execution::stop();
}

bool GameSession::restartCpu() {
    const std::lock_guard<std::mutex> lock(mutex);
    if (state != Running) return false;
    execution::start();
    return true;
}

void GameSession::run() {
#ifndef F355_NATIVE_DEVICES
    runner.init();
    struct Finish { ThreadRunner& tasks; ~Finish() { tasks.term(); } } finish{runner};
#endif
    do {
        resetRequested = false;
        execution::run();
        if (!resetRequested) break;
        flushFlash();
        dc_reset(false);
    } while (restartCpu());
}

void GameSession::start() {
    if (state == Running) return;
    requireSession(state == Loaded, "Expected loaded F355 session");
#ifndef F355_NATIVE_DEVICES
    requireSession(config::ThreadedRendering, "Expected threaded F355 render session");
    SetMemoryHandlers();
    memwatch::protect();
#endif
    {
        const std::lock_guard<std::mutex> lock(mutex);
        state = Running;
        execution::start();
        try {
            threadResult = std::async(std::launch::async, [this] {
#ifdef F355_MACHINE
                sound::startOutput();
#else
                ThreadName thread("F355 CPU");
                InitAudio();
#endif
                try {
                    run();
                } catch (...) {
                    execution::stop();
#ifdef F355_MACHINE
                    sound::stopOutput();
#else
                    TermAudio();
#endif
                    throw;
                }
#ifdef F355_MACHINE
                sound::stopOutput();
#else
                TermAudio();
#endif
            });
        } catch (...) {
            execution::stop();
            state = Loaded;
            throw;
        }
    }
    notify(Event::Resume);
}

bool GameSession::checkStatus(bool wait) {
    std::shared_future<void> worker;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        worker = threadResult;
    }
    if (!worker.valid()) return false;
    if (!wait && worker.wait_for(std::chrono::seconds(0)) == std::future_status::timeout)
        return true;
    try {
        worker.get();
    } catch (...) {
        state = Error;
        notify(Event::Pause);
        throw;
    }
    return false;
}

bool GameSession::render() {
#ifdef F355_MACHINE
    return state == Running && checkStatus() && graphics::render();
#else
    return state == Running && checkStatus() && rend_single_frame(true);
#endif
}
#ifndef F355_NATIVE_DEVICES
void GameSession::vblank() {
    notify(Event::VBlank);
    runner.execTasks();
}
#endif

void GameSession::stop() {
    {
        const std::lock_guard<std::mutex> lock(mutex);
        if (state != Running) return;
        state = Loaded;
        execution::stop();
    }
#ifdef F355_MACHINE
    graphics::cancelWait();
#else
    rend_cancel_emu_wait();
#endif
    checkStatus(true);
    flushFlash();
    notify(Event::Pause);
}

void GameSession::unloadGame() {
    try { stop(); } catch (...) { state = Error; }
    if (state != Loaded && state != Error) return;
    f355trace::finish();
#ifndef F355_NATIVE_DEVICES
    mcfg_DestroyDevices(true);
    custom_texture.terminate();
#endif
#ifdef F355_MACHINE
    graphics::clearContent();
#else
    settings.content.reset();
#endif
    state = Init;
    notify(Event::Terminate);
}
void GameSession::term() {
    unloadGame();
    if (state == Init) {
        reios_term();
#ifdef F355_MACHINE
        sound::term();
        audio::termClock();
        graphics::term();
#else
        aica::term();
        pvr::term();
#endif
        f355::console::term();
#ifdef F355_NATIVE_DEVICES
        f355::offline::release(f355::offline::lid);
#else
        libGDR_term();
#endif
        state = Terminated;
    }
    addrspace::release();
}

#ifndef F355_NATIVE_DEVICES
void EventManager::registerEvent(Event event, Callback callback, void* param) {
    unregisterEvent(event, callback, param);
    callbacks[size_t(event)].emplace_back(callback, param);
}
void EventManager::unregisterEvent(Event event, Callback callback, void* param) {
    auto& list = callbacks[size_t(event)];
    list.erase(std::remove(list.begin(), list.end(), std::make_pair(callback, param)), list.end());
}
void EventManager::broadcastEvent(Event event) {
    const auto listeners = callbacks[size_t(event)];
    for (auto entry : listeners) entry.first(event, entry.second);
}

void Emulator::setNetworkState(bool online) {
    requireSession(!online, "Network play unavailable in F355");
}
void Emulator::insertGdrom(const std::string&) { throw f355::Error("F355 uses installed files"); }
void Emulator::openGdrom() { throw f355::Error("F355 uses installed files"); }
void Emulator::step() { throw f355::Error("F355 cannot single-step"); }
void Emulator::stepRange(u32, u32) { step(); }
#endif
