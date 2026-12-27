// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "profile.h"
#include <windows.h>
#include <bcrypt.h>
#include <filesystem>
#include <fstream>
#include <memory>

namespace f355::app {
namespace fs = std::filesystem;

inline fs::path executable() {
    std::wstring path(32768, 0);
    auto n = GetModuleFileNameW(nullptr, path.data(), DWORD(path.size()));
    require(n && n < path.size(), "Cannot locate F355.exe");
    path.resize(n);
    return path;
}

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {}
    Handle(const Handle&) = delete;
    ~Handle() { if (value != INVALID_HANDLE_VALUE) CloseHandle(value); }
};

inline std::string hex(const std::string& data) {
    const char* digits = "0123456789abcdef";
    std::string text;
    for (unsigned char c : data) {
        text += digits[c >> 4];
        text += digits[c & 15];
    }
    return text;
}

class Hash {
    BCRYPT_HASH_HANDLE hash = nullptr;
public:
    Hash() {
        require(BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) == 0,
                "Cannot initialize Windows SHA-256");
    }
    Hash(const Hash&) = delete;
    ~Hash() { BCryptDestroyHash(hash); }
    void add(const void* data, size_t size) {
        require(size <= MAXDWORD && BCryptHashData(hash, (PUCHAR)data, ULONG(size), 0) == 0,
                "Cannot hash data");
    }
    std::string finish() {
        std::string result(32, 0);
        require(BCryptFinishHash(hash, (PUCHAR)result.data(), 32, 0) == 0, "Cannot finish SHA-256");
        return result;
    }
};

template<class Buffer>
std::string digest(const Buffer& bytes) {
    Hash hash;
    hash.add(bytes.data(), bytes.size());
    return hex(hash.finish());
}

inline std::string fileDigest(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "Missing file " + path.filename().u8string());
    Bytes buffer(128 * 1024);
    Hash hash;
    while (in.read(reinterpret_cast<char*>(buffer.data()), buffer.size()) || in.gcount())
        hash.add(buffer.data(), size_t(in.gcount()));
    require(in.eof() && !in.bad(), "Read failed for " + path.filename().u8string());
    return hex(hash.finish());
}

inline std::string read(const fs::path& path, size_t size) {
    std::ifstream in(path, std::ios::binary);
    std::string result(size, 0);
    require(in.read(result.data(), size) && in.peek() == EOF && !in.bad(),
            "Missing or incomplete file " + path.filename().u8string());
    return result;
}

inline void write(const fs::path& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), data.size());
    out.close();
    require(bool(out), "Cannot write " + path.filename().u8string());
}

// The per-install lock serializes publication. Replace a complete pair
// only after the temporary file is flushed to disk.
inline void publish(const fs::path& path, const std::string& data, bool overwrite) {
    auto tmp = path;
    tmp += ".tmp";
    auto handle = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, overwrite ? CREATE_ALWAYS : CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    require(handle != INVALID_HANDLE_VALUE, "Cannot open temporary save file");
    try {
        {
            Handle file(handle);
            DWORD written = 0;
            require(WriteFile(file.value, data.data(), DWORD(data.size()), &written, nullptr)
                && written == data.size() && FlushFileBuffers(file.value), "Cannot flush save file");
        }
        require(MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_WRITE_THROUGH |
                            (overwrite ? MOVEFILE_REPLACE_EXISTING : 0)), "Cannot publish save file");
    } catch (...) {
        DeleteFileW(tmp.c_str());
        throw;
    }
}

inline void replace(const fs::path& path, const std::string& data) {
    publish(path, data, true);
}

inline std::string encode(const Pair& cards) {
    std::string payload;
    for (const auto& image : cards)
        payload.append(reinterpret_cast<const char*>(image.data()), image.size());
    Hash hash;
    hash.add(payload.data(), payload.size());
    return magic + hash.finish() + payload;
}

inline void decode(const std::string& raw, Pair& cards) {
    require(raw.size() == 40 + 2 * Image{}.size() && raw.compare(0, 8, magic) == 0,
            "Invalid F355 profile");
    Hash hash;
    hash.add(raw.data() + 40, raw.size() - 40);
    require(hash.finish() == raw.substr(8, 32), "Damaged F355 profile. Check the .previous backup.");
    size_t offset = 40;
    for (auto& image : cards) {
        std::memcpy(image.data(), raw.data() + offset, image.size());
        offset += image.size();
    }
}

inline std::unique_ptr<Pair> loadCards(const fs::path& directory) {
    auto images = std::make_unique<Pair>();
    unsigned slot = 0;
    for (auto& image : *images) {
        auto bytes = read(directory / names[slot++], image.size());
        std::memcpy(image.data(), bytes.data(), image.size());
    }
    return images;
}

inline unsigned readTransactions(const fs::path& path, Transactions (&transactions)[2]) {
    std::ifstream log(path);
    std::string line;
    unsigned calls = 0;
    while (std::getline(log, line)) {
        std::replace(line.begin(), line.end(), ',', ' ');
        std::istringstream row(line);
        uint64_t tick, requestHash, replyHash;
        unsigned slot, cmd, fn, address, request, reply;
        require((row >> tick >> slot >> cmd >> fn >> address >> request >> reply >>
                 std::hex >> requestHash >> replyHash) && slot < 2, "Broken save audit");
        if (fn == saves::Card::storage) transactions[slot].event(cmd, address, request, reply);
        ++calls;
    }
    require(log.eof(), "Incomplete save audit");
    return calls;
}
} // namespace f355::app
