// SPDX-License-Identifier: GPL-2.0-or-later
// Desktop services used by the pinned video and audio backends. No host
// configuration database, directory search, translation catalog or network.
#include "../../app/desktop.h"
#include "cfg/option.h"
#include "oslib/oslib.h"
#include "oslib/i18n.h"
#include <SDL.h>
#include "serialize.h"
#include "stdclass.h"
#include <windows.h>
#include <chrono>
#include <cstdarg>
#include <fstream>
#include <mutex>

#ifdef F355_BACKEND
#include "hw/holly/holly_intc.h"
settings_t settings{};
namespace {
OnLoad consoleSettings([]() {
    auto& p = settings.platform;
    p.system = DC_PLATFORM_DREAMCAST;
    p.ram_size = 16_MB;
    p.vram_size = 8_MB;
    p.aram_size = p.bios_size = 2_MB;
    p.flash_size = 128_KB;
    p.ram_mask = p.ram_size - 1;
    p.vram_mask = p.vram_size - 1;
    p.aram_mask = p.aram_size - 1;
});
}

// Translate the backend's enum into the integer interrupt lines owned by
// the machine. Neither the renderer nor the sound chip owns an interrupt bank.
void asic_RaiseInterrupt(u32);
void asic_RaiseInterruptBothCLX(u32);
void asic_CancelInterrupt(u32);
void asic_RaiseInterrupt(HollyInterruptID event) { asic_RaiseInterrupt(u32(event)); }
void asic_RaiseInterruptBothCLX(HollyInterruptID event) { asic_RaiseInterruptBothCLX(u32(event)); }
void asic_CancelInterrupt(HollyInterruptID event) { asic_CancelInterrupt(u32(event)); }

#endif

namespace {
std::mutex noticeMutex;
std::string notice;
Uint64 noticeUntil;
std::ofstream logFile;
std::mutex logMutex;
}

void os_notify(const char* message, int ms, const char* details) {
    std::lock_guard<std::mutex> lock(noticeMutex);
    notice = message;
    if (details && *details) notice += std::string("\n") + details;
    noticeUntil = SDL_GetTicks64() + ms;
}

namespace f355::desktop {
void openLog(const std::filesystem::path& run) {
    logFile.open(run / "flycast.log", std::ios::trunc);
}
std::string currentNotice() {
    const std::lock_guard<std::mutex> lock(noticeMutex);
    return SDL_GetTicks64() < noticeUntil ? notice : std::string{};
}
} // namespace f355::desktop

void fatal_error(const char* format, ...) {
    char text[2048];
    va_list args;
    va_start(args, format);
    std::vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    ERROR_LOG(COMMON, "%s", text);
    os_notify("F355", 20000, text);
}

void GenericLog(LogTypes::LOG_LEVELS level, LogTypes::LOG_TYPE, const char* file, int line,
                const char* format, ...) {
    if (level > LogTypes::LWARNING) return;
    char message[4096];
    va_list args;
    va_start(args, format);
    std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    const char* name = file;
    for (const char* p = file; *p; ++p)
        if (*p == '/' || *p == '\\') name = p + 1;
    const std::lock_guard<std::mutex> lock(logMutex);
    if (logFile.is_open())
        logFile << getTimeMs() << ' ' << LogTypes::LOG_LEVEL_TO_CHAR[level] << ' '
                << name << ':' << line << ' ' << message << std::endl;
    else
        std::fprintf(stderr, "%s\n", message);
}

void os_SetThreadName(const char* name) {
    static const auto describe = reinterpret_cast<decltype(&SetThreadDescription)>(
        GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "SetThreadDescription"));
    wchar_t text[128];
    if (describe && MultiByteToWideChar(CP_UTF8, 0, name, -1, text, 128))
        describe(GetCurrentThread(), text);
}
[[noreturn]] void os_DebugBreak() {
    if (IsDebuggerPresent()) DebugBreak();
    std::abort();
}
u64 getTimeMs() {
    using Clock = std::chrono::steady_clock;
    static const auto start = Clock::now();
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
}

namespace i18n {
const char* T(const char* message) { return message; }
std::string Ts(const std::string& message) { return message; }
}

// The render queue and audio buffers use auto-reset events. Retain their
// interface but only consume a signal when a wait actually succeeds.
cResetEvent::cResetEvent() : state(false) {}
cResetEvent::~cResetEvent() = default;
void cResetEvent::Set() {
    {
        const std::lock_guard<std::mutex> lock(mutx);
        state = true;
    }
    cond.notify_one();
}
void cResetEvent::Reset() {
    const std::lock_guard<std::mutex> lock(mutx);
    state = false;
}
bool cResetEvent::Wait(u32 ms) {
    std::unique_lock<std::mutex> lock(mutx);
    if (!cond.wait_for(lock, std::chrono::milliseconds(ms), [this] { return state; })) return false;
    state = false;
    return true;
}
void cResetEvent::Wait() {
    std::unique_lock<std::mutex> lock(mutx);
    cond.wait(lock, [this] { return state; });
    state = false;
}

// Only VRAM and sound RAM use this allocation and snapshot interface.
void RamRegion::alloc(size_t bytes) {
    auto* memory = static_cast<u8*>(allocAligned(PAGE_SIZE, bytes));
    if (!memory) throw std::bad_alloc();
    data = memory;
    size = bytes;
    ownsMemory = true;
}
void RamRegion::free() {
    if (ownsMemory) freeAligned(data);
    setRegion(nullptr, 0);
}
void RamRegion::serialize(Serializer& out) const { out.serialize(data, size); }
void RamRegion::deserialize(Deserializer& in) { in.deserialize(data, size); }
