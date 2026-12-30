// SPDX-License-Identifier: GPL-2.0-or-later
#include "graphics.h"
#include "cockpit_textures.h"
#include "../presentation/cockpit.h"
#include <filesystem>
#include <fstream>
#include <xxhash.h>
#include "types.h"
#include "serialize.h"
#include "hw/mem/addrspace.h"
#include "hw/pvr/pvr.h"
#include "hw/pvr/pvr_mem.h"
#include "hw/pvr/pvr_regs.h"
#include "hw/pvr/Renderer_if.h"
#include "hw/pvr/ta.h"
#include "hw/pvr/elan.h"
#include "hw/sh4/sh4_sched.h"
#include "oslib/oslib.h"
#include "oslib/virtmem.h"
#include "rend/osd.h"
#include <cstring>
#include <stdexcept>
#include "debug/f355_elan.h"

extern int render_end_schid, vblank_schid;
namespace { bool allocated; }

namespace addrspace {
void protectVram(u32 addr, u32 size) { virtmem::region_lock(&vram[addr & VRAM_MASK], size); }
void unprotectVram(u32 addr, u32 size) { virtmem::region_unlock(&vram[addr & VRAM_MASK], size); }
u32 getVramOffset(void* address) {
    if (!allocated) return ~0u;
    const auto offset = reinterpret_cast<uintptr_t>(address) - reinterpret_cast<uintptr_t>(&vram[0]);
    return offset < VRAM_SIZE ? u32(offset) : ~0u;
}
}

namespace f355::graphics {
void content(const char* path, const std::string& id) {
    settings.content.path = path;
    settings.content.fileName = "F355.files";
    settings.content.title = "F355 Challenge";
    settings.content.gameId = id;

    // Prepare immutable model data before rendering starts. No file IO or
    // guest memory reads on the render thread. Only accept the US model.
    namespace cockpit = presentation::cockpit;
    cockpit::interior.clear();
    cockpit::sideInterior.clear();
    clearCockpitTextures();
    const auto directory = std::filesystem::u8path(path).parent_path();
    std::ifstream car(directory / "OBJ.000.car_pol.bin", std::ios::binary);
    std::string bytes(cockpit::end - cockpit::start, '\0');
    if (car.seekg(cockpit::start).read(bytes.data(), bytes.size()) &&
        XXH64(bytes.data(), bytes.size(), 0) == 0x70f52b63c2d897d8ULL &&
        loadCockpitTextures(directory)) {
        cockpit::interior = cockpit::decode(bytes);
        cockpit::sideInterior = cockpit::decode(bytes, true);
    }
}
void clearContent() {
    presentation::cockpit::interior.clear();
    presentation::cockpit::sideInterior.clear();
    clearCockpitTextures();
    settings.content.reset();
}
void allocate() {
    vram.alloc(VRAM_SIZE);
    allocated = true;
    vram.zero();
}
void release() {
    allocated = false;
    vram.free();
}
Byte* ram() { return &vram[0]; }
void init() { pvr::init(); }
void reset(bool hard) { pvr::reset(hard); }
void term() { pvr::term(); }
bool render() { return rend_single_frame(true); }
void cancelWait() { rend_cancel_emu_wait(); }
bool frame(std::vector<Byte>& rgb, int& width, int& height) {
    return renderer && renderer->GetLastFrame(rgb, width, height);
}
void lcd(unsigned port, Byte* pixels) { push_vmu_screen(0, port, pixels); }
void border(Word value) { VO_BORDER_COL.full = value; }
void notify(const char* message, int milliseconds) { os_notify(message, milliseconds); }
Word read(Word address) { return pvr_ReadReg(address); }
void write(Word address, Word value) { pvr_WriteReg(address, value); }

namespace {
template<class T>
T readPort(Word addr, bool upper, bool fifo) {
    if (!fifo) return pvr_read32p<T>(addr);
    return upper ? pvr_read_area4<T, true>(addr) : pvr_read_area4<T, false>(addr);
}
template<class T>
void writePort(Word addr, T value, bool upper, bool fifo) {
    if (!fifo) pvr_write32p<T>(addr, value);
    else if (upper) pvr_write_area4<T, true>(addr, value);
    else pvr_write_area4<T, false>(addr, value);
}
}
Word readWindow(Word addr, unsigned size, bool upper, bool fifo) {
    switch (size) {
    case 1: return readPort<u8>(addr, upper, fifo);
    case 2: return readPort<u16>(addr, upper, fifo);
    case 4: return readPort<u32>(addr, upper, fifo);
    default: throw std::invalid_argument("Invalid PVR read width");
    }
}
void writeWindow(Word addr, Word value, unsigned size, bool upper, bool fifo) {
    switch (size) {
    case 1: return writePort(addr, u8(value), upper, fifo);
    case 2: return writePort(addr, u16(value), upper, fifo);
    case 4: return writePort(addr, value, upper, fifo);
    default: throw std::invalid_argument("Invalid PVR write width");
    }
}
void queue(Word address, const Byte* line) {
    SQBuffer pair[2];
    static_assert(sizeof(SQBuffer) == 32);
    std::memcpy(pair[(address >> 5) & 1].data, line, sizeof(SQBuffer));
    TAWriteSQ(address, pair);
}
void packets(Word fifo, const Byte* data, Word blocks) {
    TAWrite(fifo, reinterpret_cast<const SQBuffer*>(data), blocks);
}
void vertices(const Byte* data, Word blocks) {
    ta_vtx_data(reinterpret_cast<const SQBuffer*>(data), blocks);
}
Watch framebuffer() { return {fb_watch_addr_start, fb_watch_addr_end, fb_dirty}; }
int endEvent() { return render_end_schid; }
int blankEvent() { return vblank_schid; }
void save(Serializer& out) { pvr::serialize(out); }
void load(Deserializer& in) { pvr::deserialize(in); }
} // namespace f355::graphics
