// SPDX-License-Identifier: GPL-2.0-or-later
#include "image.h"
#include <windows.h>
#include <libchdr/chd.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace f355::media {
namespace {
namespace fs = std::filesystem;
constexpr unsigned block = 2048;
constexpr unsigned maxTracks = 99;
constexpr unsigned frames = 504000; // through the last sector of 1ST_READ.BIN
constexpr char wrongDisc[] = "Select the original USA F355 Challenge disc (MK-0100).";

void check(bool ok, const char* message) {
    if (!ok) throw InvalidImage(message);
}

std::string upper(std::string text) {
    for (auto& c : text) c = char(std::toupper(static_cast<unsigned char>(c)));
    return text;
}

struct Format {
    unsigned stride, offset;
};
Format format(const std::string& type) {
    if (type == "MODE1" || type == "MODE1/2048" || type == "MODE2/2048") return {2048,0};
    if (type == "MODE1_RAW" || type == "MODE1/2352") return {2352,16};
    if (type == "MODE2_RAW" || type == "MODE2/2352" || type == "CDI/2352") return {2352,24};
    if (type == "MODE2" || type == "MODE2/2336" || type == "CDI/2336") return {2336,8};
    if (type == "AUDIO") return {2352,0};
    throw InvalidImage("Unsupported disc track format.");
}

// A track's byte offset includes any stored pregap. Synthetic gaps in a
// descriptor do not occupy space in the backing file.
struct Track {
    fs::path path;
    uint64_t start, count;
    Format layout;
};

struct FileImage final : Image {
    Track track;
    std::ifstream input;
    std::vector<char> raw;

    explicit FileImage(const Track& t) : track(t), input(t.path, std::ios::binary) {
        check(bool(input), "Cannot open the game data track.");
    }
    void read(uint32_t sector, uint32_t count, char* output) override {
        check(uint64_t(sector) + count <= track.count, "The game data track is incomplete.");
        auto [stride, offset] = track.layout;
        input.seekg(track.start + uint64_t(sector) * stride);
        if (stride == block) {
            check(bool(input.read(output, count * block)), "Cannot read the game data track.");
            return;
        }
        while (count) {
            unsigned n = std::min(128u, count);
            raw.resize(n * stride);
            check(bool(input.read(raw.data(), raw.size())), "Truncated game data track.");
            for (unsigned i = 0; i < n; ++i, output += block)
                std::memcpy(output, raw.data() + i * stride + offset, block);
            count -= n;
        }
    }
};

std::istringstream descriptor(const fs::path& path) {
    const auto size = fs::file_size(path);
    check(size && size <= 65536, "Empty or oversized disc descriptor.");
    std::string text(size, '\0');
    check(bool(std::ifstream(path, std::ios::binary).read(text.data(), size))
        && text.find('\0') == std::string::npos, "Invalid disc descriptor.");
    if (text.compare(0,3,"\xef\xbb\xbf") == 0) text.erase(0,3);
    return std::istringstream(text);
}

// Resolve only local companion files. In particular, never follow a sheet
// to a drive, network share, parent directory or Windows alternate stream.
fs::path companion(const fs::path& sheet, std::istringstream& row) {
    std::string name;
    row >> std::ws;
    if (row.peek() == '"') {
        row.get();
        std::getline(row, name, '"');
        check(!row.eof(), "Unterminated track filename.");
    } else row >> name;
    check(!name.empty() && name.find(':') == std::string::npos && name.front() != '/'
          && name.front() != '\\', "Track files must be beside the disc descriptor.");
    auto path = sheet.parent_path();
    for (const auto& part : fs::u8path(name)) {
        if (part == ".") continue;
        check(!part.empty() && part != ".." && part.native().back() != L' ' && part.native().back() != L'.',
              "Invalid relative track path.");
        path /= part;
        const auto flags = GetFileAttributesW(path.c_str());
        if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT))
            throw MissingTrack(name);
    }
    check(fs::is_regular_file(path), "Expected a regular disc track file.");
    return path;
}

Track gdi(const fs::path& path) {
    auto sheet = descriptor(path);
    unsigned tracks;
    check(bool(sheet >> tracks) && tracks && tracks <= maxTracks, "Invalid GDI track count.");
    Track data{};
    std::string line;
    for (unsigned i = 1; i <= tracks; ++i) {
        std::getline(sheet >> std::ws, line);
        std::istringstream row(line);
        unsigned number, lba, kind, stride;
        check(bool(row >> number >> lba >> kind >> stride) && number == i
              && (kind == 4 || kind == 0) && (stride == 2048 || stride == 2352), "Invalid GDI track.");
        auto file = companion(path, row);
        uint64_t start;
        const auto size = fs::file_size(file);
        check(bool(row >> start) && (row >> std::ws).eof() && start < size && (size-start)%stride == 0,
              "Invalid GDI track offset or length.");
        if (lba == 45000 && kind == 4) {
            check(data.path.empty(), "Duplicate high-density GDI track.");
            data = {file,start,(size-start)/stride,{stride,stride == 2352 ? 16u : 0u}};
        }
    }
    check((sheet >> std::ws).eof() && !data.path.empty(), "Expected a Dreamcast GDI with game data at LBA 45000.");
    return data;
}

unsigned timecode(std::istringstream& row) {
    unsigned m,s,f;
    char a,b;
    check(bool(row >> m >> a >> s >> b >> f) && a == ':' && b == ':' && m < 1000 && s < 60 && f < 75,
          "Invalid CUE track time.");
    return (m*60+s)*75+f;
}

Track cue(const fs::path& path) {
    auto sheet = descriptor(path);
    fs::path file;
    std::string line, op, type;
    unsigned tracks = 0, stride = 0;
    bool pending = false;
    Track data{};
    while (std::getline(sheet, line)) {
        std::istringstream row(line);
        if (!(row >> op)) continue;
        op = upper(op);
        if (op == "FILE") {
            check(!pending, "Missing CUE INDEX 01.");
            file = companion(path, row);
            std::string encoding;
            check(bool(row >> encoding) && upper(encoding) == "BINARY", "Use a binary Dreamcast CUE/BIN set.");
            stride = 0;
        } else if (op == "TRACK") {
            unsigned number;
            check(!pending && !file.empty() && bool(row >> number >> type) && number && number <= maxTracks
                  && ++tracks <= maxTracks, "Invalid CUE track.");
            type = upper(type);
            const auto layout = format(type);
            check(!stride || stride == layout.stride, "Mixed sector sizes in a single BIN are unsupported.");
            stride = layout.stride;
            pending = true;
        } else if (op == "INDEX") {
            unsigned index;
            check(stride && bool(row >> index), "Invalid CUE index.");
            const auto frame = timecode(row);
            if (index != 1) continue;
            const auto size = fs::file_size(file);
            check(pending && size % stride == 0 && frame < size/stride, "Invalid CUE track offset or length.");
            pending = false;
            if (type != "AUDIO")
                data = {file,uint64_t(frame)*stride,size/stride-frame,format(type)};
        }
    }
    check(!pending && !data.path.empty(), "Missing CUE data track or INDEX 01.");
    return data;
}

// DiscJuggler stores the session table after the track bytes. Versions
// 2 and 3 use an absolute table offset, 3.5 counts back from EOF.
struct Table {
    std::string bytes;
    size_t pos = 0;
    const char* take(size_t n) {
        check(n <= bytes.size()-pos, "Truncated CDI track table.");
        pos += n;
        return bytes.data()+pos-n;
    }
    unsigned number(unsigned width = 4) {
        unsigned value = 0;
        std::memcpy(&value, take(width), width); // little endian on Windows x64
        return value;
    }
};

Track cdi(const fs::path& path) {
    constexpr unsigned v2 = 0x80000004, v35 = 0x80000006;
    const auto size = fs::file_size(path);
    std::ifstream input(path,std::ios::binary);
    Table footer{std::string(8,'\0')};
    check(size >= 10 && bool(input.seekg(size-8).read(footer.bytes.data(),8)), "Missing CDI footer.");
    const auto version = footer.number(), offset = footer.number();
    check(version >= v2 && version <= v35 && offset && offset < size, "Invalid DiscJuggler CDI footer.");
    const auto end = version == v35 ? size-offset : offset;
    check(end < size-8 && size-end <= 1024*1024, "Invalid CDI table offset.");
    Table table{std::string(size-end-8,'\0')};
    check(bool(input.seekg(end).read(table.bytes.data(),table.bytes.size())), "Cannot read CDI table.");
    auto sessions = table.number(2);
    check(sessions && sessions <= maxTracks, "Invalid CDI session count.");
    uint64_t base = 0;
    Track data{};
    unsigned tracks = 0;
    while (sessions--) {
        auto count = table.number(2);
        tracks += count;
        check(tracks <= maxTracks, "Invalid CDI track count.");
        while (count--) {
            if (table.number()) table.take(8);
            for (int i = 0; i < 2; ++i)
                check(std::memcmp(table.take(10), "\0\0\1\0\0\0\xff\xff\xff\xff",10) == 0,
                      "Invalid CDI track marker.");
            table.take(4);
            table.take(table.number(1)); // original filename, never opened
            table.take(19);
            if (table.number() == 0x80000000) table.take(8);
            table.take(2);
            auto gap = table.number(), length = table.number();
            table.take(6);
            auto mode = table.number();
            table.take(16);
            auto total = table.number();
            table.take(16);
            auto code = table.number();
            constexpr unsigned widths[] = {2048,2336,2352,0,2448};
            check(mode <= 2 && code < 5 && widths[code] && gap <= total && length <= total-gap
                  && total <= (end-base)/widths[code], "Invalid CDI track length or format.");
            const unsigned stride = widths[code];
            if (mode) {
                const unsigned skip = stride == 2048 ? 0 : stride == 2336 ? 8 : mode == 1 ? 16 : 24;
                data = {path,base+uint64_t(gap)*stride,length,{stride,skip}};
            }
            base += uint64_t(total)*stride;
            table.take(29);
            if (version != v2) {
                table.take(5);
                if (table.number() == 0xffffffff) table.take(78);
            }
        }
        table.take(version == v2 ? 12 : 13);
    }
    check(!data.path.empty(), "No data track in the CDI image.");
    return data;
}

struct ChdImage final : Image {
    // chd_open_file borrows the FILE. Close the decoder first.
    std::unique_ptr<FILE, decltype(&std::fclose)> file{nullptr,std::fclose};
    std::unique_ptr<chd_file, decltype(&chd_close)> disc{nullptr,chd_close};
    std::vector<uint8_t> hunk;
    unsigned start = 0, offset = 0, cached = UINT32_MAX;

    explicit ChdImage(const fs::path& path) {
        file.reset(_wfopen(path.c_str(),L"rb"));
        unsigned char header[16];
        check(file && std::fread(header,1,16,file.get()) == 16
              && !std::memcmp(header,"MComprHD",8) && header[15] == 5,
              "Select a Dreamcast CHD v5 image.");
        chd_header info{};
        check(chd_read_header_file(file.get(),&info) == CHDERR_NONE && info.version == 5 && info.unitbytes == 2448
              && info.hunkbytes && info.hunkbytes % 2448 == 0 && info.hunkbytes <= 1024*1024
              && info.logicalbytes >= uint64_t(frames)*2448 && info.logicalbytes <= 600000ull*2448,
              "Invalid Dreamcast CHD geometry.");
        chd_file* opened = nullptr;
        check(chd_open_file(file.get(),CHD_OPEN_READ,nullptr,&opened) == CHDERR_NONE, "Cannot open this CHD.");
        disc.reset(opened);
        hunk.resize(info.hunkbytes);
        // CHD aligns each track to four frames, regardless of hunk size.
        unsigned base = 0;
        for (unsigned i = 0; i < maxTracks; ++i) {
            char text[512]{};
            uint32_t size, tag;
            if (chd_get_metadata(opened,CHDMETATAG_WILDCARD,i,text,sizeof(text)-1,&size,&tag,nullptr)
                != CHDERR_NONE) break;
            if (tag != GDROM_TRACK_METADATA_TAG && tag != GDROM_OLD_METADATA_TAG
                && tag != CDROM_TRACK_METADATA2_TAG && tag != CDROM_TRACK_METADATA_TAG) continue;
            char type[32];
            unsigned number, count;
            check(size < sizeof(text) && std::sscanf(text,"TRACK:%u TYPE:%31s SUBTYPE:%*31s FRAMES:%u",
                  &number,type,&count) == 3 && count && count <= 600000, "Invalid CHD track metadata.");
            if (count >= frames && std::strcmp(type,"AUDIO") != 0) {
                check(uint64_t(base+count)*2448 <= info.logicalbytes, "Incomplete CHD game data track.");
                start = base;
                offset = format(type).offset;
                return;
            }
            base += (count+3)&~3u;
        }
        throw InvalidImage(wrongDisc);
    }
    void read(uint32_t sector, uint32_t count, char* output) override {
        check(uint64_t(sector)+count <= frames, "Invalid CHD sector range.");
        const unsigned perHunk = unsigned(hunk.size()/2448);
        for (unsigned i = start+sector; count; ++i, --count, output += block) {
            if (i/perHunk != cached) {
                check(chd_read(disc.get(),i/perHunk,hunk.data()) == CHDERR_NONE, "Cannot decode the CHD game data.");
                cached = i/perHunk;
            }
            std::memcpy(output,hunk.data()+i%perHunk*2448+offset,block);
        }
    }
};
} // namespace

std::unique_ptr<Image> openImage(const fs::path& source) try {
    check(fs::is_regular_file(source), "Select a disc image file.");
    const auto ext = upper(source.extension().u8string());
    if (ext == ".CHD") return std::make_unique<ChdImage>(source);
    Track track{};
    if (ext == ".GDI") track = gdi(source);
    else if (ext == ".CUE") track = cue(source);
    else if (ext == ".CDI") track = cdi(source);
    else if (ext == ".ISO") track = {source,0,fs::file_size(source)/block,{block,0}};
    else throw InvalidImage("Select a CHD, GDI, CUE, CDI or high-density ISO.");
    return std::make_unique<FileImage>(track);
} catch (const fs::filesystem_error&) {
    throw InvalidImage("Cannot read the selected image or its tracks. Check the files and their permissions.");
}
} // namespace f355::media
