// SPDX-License-Identifier: GPL-2.0-or-later
#include "f355_types.h"
#ifdef F355_MACHINE
#include "../../machine/clock.h"
#include "../../av/graphics.h"
#include "../../av/sound.h"
#endif
#include "../../saves/card.h"
#ifdef F355_NATIVE_DEVICES
#include "f355_accessories.h"
#ifndef F355_MACHINE
#include "rend/osd.h"
#endif
#else
#ifndef F355_MACHINE
#include "hw/maple/maple_if.h"
#endif
#endif
#ifndef F355_MACHINE
#include "hw/sh4/sh4_sched.h"
#include "hw/aica/sgc_if.h"
#endif
#include <nowide/cstdio.hpp>
#include <nowide/cstdlib.hpp>
#include <xxhash.h>
#include <filesystem>
#include <fstream>
#include <memory>

namespace {
using f355::saves::Card;
namespace fs = std::filesystem;
std::string env(const char* key) {
    const char* p = nowide::getenv(key);
    return p ? p : "";
}
constexpr const char* filenames[] = {"MK-0100_vmu_save_A1.bin", "vmu_save_A2.bin"};

struct Session {
    const std::string output = env("F355_RUN_DIR");
    const std::string mode = env("F355_SAVE_MODE");
    const bool shadow = mode == "shadow";
    Card cards[2];
    FILE* audit = nullptr;
    u64 calls = 0, compared = 0;
    Session() {
        const auto home = env("F355_RUNTIME_DIR");
        if (home.empty() || output.empty() || (!shadow && mode != "native"))
            throw f355::Error("Missing F355 save configuration");
        for (unsigned i = 0; i < 2; ++i) {
            auto& data = cards[i].data;
            std::ifstream in(fs::u8path(home) / "data" / filenames[i], std::ios::binary);
            if (!in.read(reinterpret_cast<char*>(data.data()), data.size()) || in.peek() != EOF)
                throw f355::Error("Missing or invalid F355 card " + std::to_string(i));
        }
        if (env("F355_SAVE_AUDIT") == "1") {
            audit = nowide::fopen((output + "/save-events.csv").c_str(), "wbx");
            if (!audit) throw f355::Error("Cannot create F355 save audit");
        }
    }
    ~Session() { if (audit) fclose(audit); }
};
std::unique_ptr<Session> session;

#ifdef F355_NATIVE_DEVICES
} // namespace
void f355::accessories::open() {
    if (!session) session = std::make_unique<Session>();
    if (session->shadow) throw f355::Error("Native cards require a local profile");
}
u32 f355::accessories::card(unsigned bus_port, const u32* in, u32 bytes, u32* out) {
        if (!session || bus_port > 1) throw f355::Error("Missing F355 card");
        u32* reply = out;
#else
struct Device final : maple_device {
    std::shared_ptr<maple_device> oracle;
    Device() { config = nullptr; }
    MapleDeviceType get_device_type() override { return MDT_SegaVMU; }
    void OnSetup() override {
        if (bus_id || bus_port > 1) throw f355::Error("Expected F355 cards A1 and A2");
        if (!session) session = std::make_unique<Session>();
        if (session->shadow) {
            // Setup installs the reference temporarily. The outer Setup
            // registers this adapter when OnSetup returns.
            oracle = maple_Create(MDT_SegaVMU);
            oracle->Setup(bus_id, bus_port, player_num);
        }
    }
    const void* getData(size_t& size) const override {
        auto& bytes = session->cards[bus_port].data;
        size = bytes.size();
        return bytes.data();
    }
    u32 RawDma(const u32* in, u32 bytes, u32* out) override {
        u32 expected[256]{};
        u32* reply = oracle ? expected : out;
#endif
        auto& s = *session;
        auto& card = s.cards[bus_port];
        const u32 cmd = in[0] & 255;
        u32 n;
        try {
            n = card.transfer(in, bytes, reply, bus_port);
        } catch (const std::exception& error) {
            throw f355::Error(std::string(error.what()) + " command " + std::to_string(cmd)
                 + " size " + std::to_string(bytes) + " function " + std::to_string(bytes >= 8 ? in[1] : 0)
                 + " address " + std::to_string(bytes >= 12 ? in[2] : 0));
        }
#ifndef F355_NATIVE_DEVICES
        if (oracle) {
            if (oracle->RawDma(in, bytes, out) != n || std::memcmp(expected, out, n))
                throw f355::Error("F355 VMU reply mismatch on command " + std::to_string(cmd));
            if (cmd == 12 && in[1] == Card::storage) {
                size_t size = 0;
                const void* data = oracle->getData(size);
                if (!data || size != card.data.size() || std::memcmp(data, card.data.data(), size))
                    throw f355::Error("F355 VMU storage mismatch");
            }
            ++s.compared;
        } else
#endif
        if (cmd == 12 && in[1] == Card::screen) {
            // The host can display the VMU LCD without owning its memory.
            u8 pixels[48 * 32];
            for (unsigned i = 0; i < sizeof(pixels); ++i)
                pixels[i] = card.lcd[i / 48 * 6 + 5 - i % 48 / 8] & (1 << (i % 8)) ? 0 : 255;
#ifdef F355_NATIVE_DEVICES
#ifdef F355_MACHINE
            f355::graphics::lcd(bus_port, pixels);
#else
            push_vmu_screen(0, bus_port, pixels);
#endif
#else
            config->SetImage(pixels);
#endif
        } else if (cmd == 14) {
#ifdef F355_MACHINE
            f355::sound::beep(in[2] & 255, (in[2] >> 8) & 255);
#else
            aica::sgc::vmuBeep(in[2] & 255, (in[2] >> 8) & 255);
#endif
        } else if (cmd == 3 || cmd == 4) {
#ifdef F355_MACHINE
            f355::sound::beep(0, 0);
#else
            aica::sgc::vmuBeep(0, 0);
#endif
        }
        ++s.calls;
        if (s.audit)
            fprintf(s.audit, "%llu,%u,%u,%u,%u,%u,%u,%016llx,%016llx\n",
                    sh4_sched_now64(), unsigned(bus_port), cmd, bytes >= 8 ? in[1] : 0,
                    bytes >= 12 ? in[2] : 0, bytes, n,
                    static_cast<unsigned long long>(XXH64(in, bytes, 0)),
                    static_cast<unsigned long long>(XXH64(out, n, 0)));
        return n;
    }
#ifndef F355_NATIVE_DEVICES
};
} // namespace

#ifdef F355_STANDALONE
std::shared_ptr<maple_device> f355CreateController();
#endif

// Redirect only the Maple configuration unit's device factory. Native
// launches never construct a Flycast VMU or open a host VMU backing file.
std::shared_ptr<maple_device> f355CreateDevice(MapleDeviceType type) {
    if (type == MDT_SegaVMU) return std::make_shared<Device>();
#ifdef F355_STANDALONE
    if (type == MDT_SegaController) return f355CreateController();
    throw f355::Error("Unsupported standalone Maple device");
#else
    return maple_Create(type);
#endif
}

#endif

// The quick slot references these cards. Loading never replaces them.
void f355SnapshotCards(std::array<f355::saves::Image, 2>& images) {
    if (!session || session->shadow || !session->audit || fflush(session->audit))
        throw f355::Error("Save cards unavailable");
    for (unsigned i = 0; i < 2; ++i) {
        if (!session->cards[i].idle()) throw f355::Error("Wait for the card write to finish");
        images[i] = session->cards[i].data;
    }
}

void f355FinishSaves() {
    if (!session) return;
    auto& s = *session;
    if (s.audit) {
        const bool bad = ferror(s.audit) != 0;
        const int rc = fclose(s.audit);
        s.audit = nullptr;
        if (bad || rc) throw f355::Error("Failed to close F355 save audit");
    }
    // These are private run outputs. The launcher can publish both together
    // only after a clean exit and a complete, strict execution report.
    auto dir = fs::u8path(s.output) / "cards";
    if (!fs::create_directory(dir)) throw f355::Error("F355 card output exists");
    for (unsigned i = 0; i < 2; ++i) {
        const auto& bytes = s.cards[i].data;
        std::ofstream file(dir / filenames[i], std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        file.close();
        if (!file) throw f355::Error("Failed to export F355 card");
    }
    FILE* f = nowide::fopen((s.output + "/save-report.json").c_str(), "wbx");
    if (!f) throw f355::Error("Cannot create F355 save report");
    const auto& a = s.cards[0];
    const auto& b = s.cards[1];
    const int n = fprintf(f,
        "{\"mode\":\"%s\",\"calls\":%llu,\"host_calls\":%llu,\"idle\":%s,"
        "\"reads\":[%u,%u],\"writes\":[%u,%u],\"blocks\":[%u,%u]}\n",
        s.mode.c_str(), s.calls, s.compared, a.idle() && b.idle() ? "true" : "false",
        a.reads, b.reads, a.writes, b.writes, a.blocks, b.blocks);
    if (fclose(f) || n < 0) throw f355::Error("Failed to close F355 save report");
}
