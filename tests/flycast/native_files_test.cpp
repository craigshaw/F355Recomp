// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/files/native_files.h"
#include "../../src/runtime/files/drive.h"
#include <array>
#include <chrono>
#include <iostream>

using namespace f355::files;
namespace fs = std::filesystem;

static void check(bool ok) {
    if (!ok) throw std::runtime_error("Native file test failed");
}
template<class F> void reject(F fn) {
    try { fn(); } catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid input unexpectedly accepted");
}

struct Fixture {
    fs::path dir = fs::current_path() / ("file-test-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path index = dir / "test.files";
    Fixture() { check(fs::create_directory(dir)); }
    ~Fixture() {
        for (const char* name : {"test.files", "A", "B", "C"}) fs::remove(dir / name);
        fs::remove(dir);
    }
    void write(const std::string& name, const std::string& text) {
        std::ofstream f(dir / name, std::ios::binary);
        check(bool(f << text));
    }
};

static void testReader() {
    Fixture tmp;
    const std::string hash(64, '0');
    const auto prefix = "F355-USA-1\n45150 2051 " + hash + " A\n";
    tmp.write("A", std::string(2048, 'a') + "end");
    tmp.write("B", std::string(2048, 'b'));
    tmp.write("C", "last");
    tmp.write("test.files", prefix + "45152 2048 " + hash + " B\n45154 4 " + hash + " C\n");
    std::array<std::uint8_t, 4096> bytes{};
    {
        Reader reader(tmp.index);
        reader.read(45151, 2, bytes.data());
        check(std::memcmp(bytes.data(), "end", 3) == 0);
        check(std::all_of(bytes.begin()+3, bytes.begin()+2048, [](auto c) {return c == 0;}));
        check(std::all_of(bytes.begin()+2048, bytes.end(), [](auto c) {return c == 'b';}));
        reader.read(45150, 1, bytes.data());
        check(bytes[0] == 'a' && bytes[2047] == 'a');
        auto expected = bytes;
        reader.read(45150, 0, nullptr);
        reject([&] { reader.read(45152, 2, bytes.data()); }); // crosses a gap
        reject([&] { reader.read(45149, 1, bytes.data()); });
        reject([&] { reader.read(45154, 0xffffffff, bytes.data()); });
        reject([&] { reader.read(45154, 1, nullptr); });
        tmp.write("C", "x"); // truncate after mounting
        reject([&] { reader.read(45154, 1, bytes.data()); });
        check(bytes == expected);
    }
    for (auto bad : {"45151 2048 " + hash + " B", "45152 2048 " + hash + " ../B",
                     "45152 4 " + hash + " C", "549299 2051 " + hash + " A",
                     "45152 0 " + hash + " missing", std::string("bad")}) {
        tmp.write("test.files", prefix + bad);
        reject([&] { Reader invalid(tmp.index); });
    }
}

static void testQueue() {
    ReadQueue queue;
    check(queue.available() && !queue.startTransfer() && queue.poll(42) == ReadQueue::idle);
    reject([&] { queue.submit(42, 45150, 0, 0, 65536); });
    reject([&] { queue.submit(42, 45150, 1, 65536-2047, 65536); });
    reject([&] { queue.submit(42, 549299, 2, 0, 65536); });
    check(queue.submit(42, 45150, 11, 128, 65536) == 42);
    check(queue.poll(42) == ReadQueue::busy && queue.transferred() == 0);
    check(queue.startTransfer() == 1000000 && queue.startTransfer() == 0);
    int sent = 0;
    auto transfer = [&](unsigned offset, unsigned fad, unsigned count) {
        check(offset == 128 + unsigned(sent) * 2048 && fad == 45150 + unsigned(sent));
        check(count == (sent == 10 ? 1u : 5u));
        sent += count;
    };
    check(queue.advance(transfer) == 1000000 && queue.transferred() == 10240);
    check(queue.advance(transfer) == 4096 && queue.transferred() == 20480);
    check(queue.poll(42) == ReadQueue::busy);
    check(queue.advance(transfer) == 0 && sent == 11 && queue.transferred() == 22528);
    check(queue.poll(99) == ReadQueue::idle && !queue.available());
    check(queue.submit(43, 45150, 1, 0, 65536) == 0);
    check(queue.poll(42) == ReadQueue::complete && queue.poll(42) == ReadQueue::idle);
    check(queue.submit(43, 45150, 5, 0, 10240) == 43 && queue.startTransfer() == 20480);
    reject([&] { queue.advance([](auto, auto, auto) { throw std::runtime_error("short read"); }); });
    check(queue.transferred() == 0 && queue.poll(43) == ReadQueue::busy);
}

static void testDrive() {
    using Word = std::uint32_t;
    using Words = std::array<Word, 4>;
    std::array<std::uint8_t, 4096> ram{};
    const Word params = 0x8c000000, reply = 0xac000010, output = 0x0c000020;
    Drive drive;
    Word r0 = 0;
    auto call = [&](Word op, Word arg = 0, Word param = 0) {
        return drive.call(op, arg, param, r0, ram.data(), ram.size());
    };
    auto setArgs = [&](Words words) { std::memcpy(ram.data(), words.data(), 16); };
    auto read = [&](Word offset) {
        Words words;
        std::memcpy(words.data(), ram.data() + offset, 16);
        return words;
    };
    auto collect = [&](Word id, Word size) {
        call(1, id, reply);
        check(r0 == 2 && drive.idle() && read(16) == Words{0, 0, size, 0});
        call(1, id, reply);
        check(r0 == 0);
    };
    setArgs({output});
    call(0, 30, params);
    check(r0 == 2 && !drive.idle());
    call(1, 2, reply);
    check(r0 == 1 && read(32) == Words{});
    call(0, 31, params);
    check(r0 == 0);
    call(2);
    check(read(32) == Words{0, 180, 25, 8});
    call(1, 3, reply);
    check(r0 == 0 && !drive.idle());
    collect(2, 10);
    setArgs({256, 65537, 258, 259});
    call(0, 31, params);
    setArgs({output}); // command retains its own parameter copy
    call(2);
    collect(3, 10);
    call(3);
    call(0, 30, params);
    call(2);
    check(read(32) == Words{0, 1, 2, 3});
    collect(2, 10);
    call(0, 24);
    call(2);
    collect(3, 0);
    call(0, 40, params);
    ram[60] = 0xff;
    call(2);
    check(ram[32] == 'G' && ram[59] == 2 && ram[60] == 0xff);
    collect(4, 0);
    setArgs({45150, 1, 0xac000800});
    call(0, 17, params);
    check(r0 == 5 && call(2) == 4096 && call(2) == 0);
    reject([&] { call(3); });
    call(4, output);
    check(r0 == 0 && read(32)[0] == 1 && read(32)[1] == 128);
    check(!drive.advance([](Word offset, Word fad, Word size) {
        check(offset == 2048 && fad == 45150 && size == 1);
    }));
    collect(5, 2048);
    reject([&] { call(0, 16, params); });
    reject([&] { call(0, 17, 0x8c000ff8); });
    reject([&] { call(4, 0xa0000000); });
    reject([&] { call(4, 0x8c000001); });
    reject([&] { call(5); });
}

int main() {
    testReader();
    testQueue();
    testDrive();
}
