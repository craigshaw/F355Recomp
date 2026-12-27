// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone profile validation with synthetic directory entries and block chains.
#include "../../src/runtime/app/car_settings.h"
#include "../../src/runtime/app/driver_name.h"
#include <cstdio>
#include <memory>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using namespace f355::app;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("F355 profile test failed");
}

template<class Fn>
static void reject(Fn fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    check(false);
}

static void word(Byte* p, unsigned value) {
    p[0] = Byte(value);
    p[1] = Byte(value >> 8);
}

static void file(Image& card, unsigned first, unsigned length, const char* name, unsigned row = 0) {
    auto entry = &card[253 * 512 + row * 32];
    *entry = 0x33;
    word(entry + 2, first);
    std::memcpy(entry + 4, name, 12);
    word(entry + 24, length);
    for (unsigned i = 0; i < length; ++i)
        word(&card[254 * 512 + 2 * (first + i)], i + 1 == length ? 0xfffa : first + i + 1);
    auto data = &card[first * 512];
    std::fill_n(data, 16, ' ');
    data[64] = 1;
    data[72] = 1;
    data[640] = 1;
    // binascii.crc_hqx over the VMS header, icon and one payload byte.
    word(data + 70, 0xa277);
}

// The integration check pipes one disposable VMU through the same mapping.
// This test never opens a player save for writing.
static void fixture(Image& card, const std::string& op) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    check(std::fread(card.data(), 1, card.size(), stdin) == card.size());
    if (op == "name" || op == "identify") {
        std::string table(64, 0);
        check(std::fread(table.data(), 1, table.size(), stdin) == table.size());
        PlayerData player(table);
        if (op == "name") player.put(card, {"CRAIG", "CA"});
        else {
            const auto driver = player.read(inspect(card).player);
            std::printf("%s/%s\n", driver.name.c_str(), driver.country.c_str());
            auto copy = std::make_unique<Image>(card);
            player.put(*copy, driver);
            check(*copy == card);
            return;
        }
    }
    check(std::getchar() == EOF);
    if (op == "prepare") {
        car_settings::put(card, {"PIT", 27, 1});
    }
    if (op == "prepare" || op == "name") {
        check(std::fwrite(card.data(), 1, card.size(), stdout) == card.size());
    } else {
        check(op == "list");
        for (const auto& s : car_settings::read(inspect(card).system))
            if (s.number) std::printf("%s #%u %s\n", s.name.c_str(), s.number, car_settings::colours[s.colour]);
    }
}

static void setups(Image& card) {
    // Give SYS a real-sized, empty payload and swap two blocks in its chain.
    auto data = &card[8 * 512];
    word(data + 72, 6478);
    data[640] = 0;
    data[640 + 0x16a0] = 0xff; // non-stock tuning on an existing setup
    data[640 + 0x168c] = 'A';
    data[640 + 0x169c] = 1;
    word(data + 640 + 6476, cardCrc(data + 640, 6476));
    word(data + 70, 0);
    word(data + 70, cardCrc(data, 640 + 6478));
    for (unsigned i = 0; i < 512; ++i) std::swap(card[20*512+i], card[21*512+i]);
    word(&card[254*512+19*2], 21);
    word(&card[254*512+21*2], 20);
    word(&card[254*512+20*2], 0xfffa);
    auto before = std::make_unique<Image>(card);
    for (auto s : {CarSetup{"",1,0}, {"A",0,0}, {"A",100,0}, {"A",1,8}, {"ABCDEFGHIJKLM",1,0}})
        reject([&]{ car_settings::put(card,s); });
    check(card == *before);
    car_settings::put(card, {"A", 99, 7});
    car_settings::put(card, {"B", 1, 0});
    auto dir = inspect(card);
    auto entries = car_settings::read(dir.system);
    check(entries[0].name == "A" && entries[0].number == 99 && entries[0].colour == 7);
    check(entries[1].name == "B" && entries[1].number == 1 && !entries[2].number);
    check(dir.system.payload[0x16a0] == 0xff && dir.player.payload == inspect(*before).player.payload);
    dir.system.payload.back() ^= 1;
    reject([&]{ car_settings::read(dir.system); });
    for (unsigned i = 2; i < 16; ++i) car_settings::put(card, {std::to_string(i), i, i % 8});
    reject([&]{ car_settings::put(card, {"EXTRA", 24, 1}); });
    car_settings::put(card, {"A", 28, 2});
    check(car_settings::read(inspect(card).system)[0].number == 28);
}

static void identity(Image& card) {
    // Standard alphabet for synthetic data. The installed game supplies its
    // own table in the integration test. Start with a blank US player.
    const std::string table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    reject([&]{ PlayerData invalid(table.substr(1)); });
    PlayerData player(table);
    auto file = inspect(card).player;
    reject([&]{ player.read(file); });
    File fresh;
    fresh.payload = player.initial(std::string(0x160000, 'x'));
    const auto driver = player.read(fresh);
    check(driver.name.empty() && driver.country == "US");
    check(fresh.payload[64] == 'x' && fresh.payload[0x780] == 'x');
    file.payload.resize(3456);
    word(&card[72], 3456);
    auto field = file.payload.begin() + 0x380;
    std::fill_n(field, 1024, 'A');
    const std::string blank = "ICAgICAgICAgICAgIFVTAAEA";
    std::copy(blank.begin(), blank.end(), field + 48);
    const std::string tail = "AKYK";
    std::copy(tail.begin(), tail.end(), field + 1020);
    updatePayload(card, file);
    auto first = player.read(inspect(card).player);
    check(first.name.empty() && first.country == "US");
    for (const auto* code : {"CA", "MX", "--", "US"}) {
        player.put(card, {"ABCDEFGHIJKL", code});
        auto current = player.read(inspect(card).player);
        check(current.name == "ABCDEFGHIJKL" && current.country == code);
    }
    player.put(card, first);
    check(inspect(card).player.payload == file.payload);
    reject([&]{ player.put(card, {"ABCDEFGHIJKLM", "US"}); });
    reject([&]{ player.put(card, {"ABC", "GB"}); });
    field[90] = 'B';
    reject([&]{ player.read(file); });
}

int main(int argc, char** argv) {
    auto image = std::make_unique<Image>();
    auto& card = *image;
    if (argc == 2) { fixture(card, argv[1]); return 0; }
    auto root = &card[255 * 512];
    std::fill_n(root, 16, 0x55);
    unsigned geometry[] = {255, 0, 255, 254, 1, 253, 13};
    for (int i = 0; i < 7; ++i) word(root + 64 + 2 * i, geometry[i]);
    check(!inspect(card).populated());
    file(card, 0, 8, "F355DATA.PLY");
    reject([&]{ inspect(card); });
    file(card, 8, 14, "F355DATA.SYS", 1);
    auto dir = inspect(card);
    check(dir.player.payload == Bytes{1} && dir.system.payload == Bytes{1});
    reject([&]{ car_settings::read(dir.system); });
    auto settings = std::make_unique<Image>(card);
    setups(*settings);
    *settings = card;
    identity(*settings);
    check(dir.player.description.empty());
    card[1] = 'A';
    word(&card[70], 0x2602);
    check(inspect(card).player.description == "A");
    card[640] ^= 1;
    reject([&]{ inspect(card); });
    card[640] ^= 1;
    word(&card[254 * 512], 0);
    reject([&]{ inspect(card); });

    // Loading during boot can skip the initial VMU reads. Even then a
    // partially written file or an incorrect report must be rejected.
    Transactions resumed(dir);
    check(!resumed.complete(0, 0, 0));
    check(resumed.complete(0, 0, 0, true));
    check(!resumed.complete(1, 0, 0, true));
    resumed.event(12, dir.system.writes.front() << 24, 140, 4);
    check(!resumed.complete(0, 1, 0, true));

    Transactions tx(dir);
    tx.event(11, 0, 12, 524);
    check(tx.complete(1, 0, 0));
    for (unsigned i = 0; i < 26; ++i) {
        unsigned block = i < 8 ? i : i == 8 || i == 24 ? 253 : i == 9 || i == 25 ? 254 : i - 2;
        for (unsigned phase = 0; phase < 4; ++phase)
            tx.event(12, block << 24 | phase << 8, 140, 4);
        check(!tx.complete(1, 4 * (i+1), i+1));
        tx.event(13, block << 24 | 1024, 12, 4);
        check(tx.complete(1, 4 * (i+1), i+1) == (i == 25));
    }
    reject([&]{ tx.event(12, 1 << 24, 140, 4); });
    check(!tx.complete(1, 103, 26));

    // A setup save may stand alone or precede/follow a normal save.
    auto write = [](Transactions& t, unsigned block) {
        for (unsigned phase = 0; phase < 4; ++phase)
            t.event(12, block << 24 | phase << 8, 140, 4);
        t.event(13, block << 24 | 1024, 12, 4);
    };
    Transactions mixed(dir);
    mixed.event(11, 0, 12, 524);
    unsigned committed = 0;
    for (bool includePlayer : {false, true, false}) {
        if (includePlayer) {
            for (auto block : dir.player.writes) {
                write(mixed, block);
                ++committed;
                check(!mixed.complete(1, 4 * committed, committed));
            }
        }
        for (auto block : dir.system.writes) {
            write(mixed, block);
            ++committed;
            check(mixed.complete(1, 4 * committed, committed) == (block == 254));
        }
    }
    // Laps are independent of PLY and SYS. Keep the selected chain until
    // the last commit, including the directory and allocation table.
    word(&card[254 * 512], 1);
    file(card, 22, 17, "F355DATA.MTG", 2);
    file(card, 39, 23, "F355DATA.SZS", 3);
    auto laps = inspect(card);
    check(laps.laps.size() == 2 && laps.laps.at("F355DATA.MTG").payload == Bytes{1});
    Transactions lapWrites(laps);
    unsigned n = 0;
    for (const auto* f : {&laps.laps.at("F355DATA.MTG"), &laps.system,
                          &laps.laps.at("F355DATA.SZS"), &laps.laps.at("F355DATA.MTG")}) {
        for (auto block : f->writes) {
            write(lapWrites, block);
            ++n;
            check(lapWrites.complete(0, 4*n, n, true) == (block == 254));
        }
    }
    Transactions interrupted(laps);
    write(interrupted, 22);
    reject([&]{ write(interrupted, 39); });
    card[22*512 + 640] ^= 1;
    reject([&]{ inspect(card); });
    card[22*512 + 640] ^= 1;
    word(&card[254*512 + 22*2], 0);
    reject([&]{ inspect(card); });

    Transactions broken(dir);
    write(broken, 0);
    reject([&]{ write(broken, 8); });
    Transactions skipped(dir);
    write(skipped, 8);
    reject([&]{ write(skipped, 10); });
}
