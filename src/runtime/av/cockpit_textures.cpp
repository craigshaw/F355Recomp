// SPDX-License-Identifier: GPL-2.0-or-later
#include "cockpit_textures.h"
#include "../presentation/cockpit.h"
#include "hw/pvr/ta_ctx.h"
#include "rend/dx11/dx11_texture.h"
#include "rend/dx11/dx11context.h"
#include <fstream>
#include <memory>
#include <xxhash.h>

namespace f355::graphics {
namespace {
using namespace presentation::cockpit;

// US OBJ.002.car_texdata.bin. These RGB565 materials aren't bound by the
// race. Keep them private to the renderer, outside guest VRAM and its cache.
struct Material {
    Surface surface;
    unsigned offset, side;
    std::uint64_t hash;
    PixelBuffer<u32> pixels;
    std::unique_ptr<DX11Texture> texture;
};
Material materials[] = {
    {pillar,  0x121160, 64, 0x19375e43ce772418ULL}, // 122
    {mount,   0x00c200, 32, 0x928ec2b5482621c7ULL}, // 13
    {cage,    0x120960, 32, 0x958d7bedd1dacc60ULL}, // 121
    {cable,   0x06e760, 32, 0x0ffc97a5b4cefce5ULL}, // 64
    {collars, 0x004000, 32, 0x0b1d3b26f30d518cULL}, // 4
    {glass,   0x08e760, 64, 0x6857e60a2d1372c5ULL}, // 74
    {door,    0x00a600, 64, 0x399067603c6e7668ULL}, // 11
    {lowerDash, 0x121d60, 64, 0xa7a2aeaff1a0ec17ULL}, // 123
};
static_assert(std::size(materials) == surfaces - raceSurfaces);
ID3D11Device* uploadedTo = nullptr;
}

void clearCockpitTextures() {
    uploadedTo = nullptr;
    for (auto& m : materials) {
        m.texture.reset();
        m.pixels.deinit();
    }
}

bool loadCockpitTextures(const std::filesystem::path& directory) {
    std::ifstream file(directory / "OBJ.002.car_texdata.bin", std::ios::binary);
    for (auto& m : materials) {
        // The 64x64 images use a 2 KiB codebook and 1024 block indices.
        // Expand locally so the renderer's live VQ codebook is never changed.
        const bool vq = m.side == 64;
        const unsigned size = vq ? 3072 : 2048;
        u8 bytes[3072];
        if (!file.seekg(m.offset).read(reinterpret_cast<char*>(bytes), size) ||
            XXH64(bytes, size, 0) != m.hash) {
            clearCockpitTextures();
            return false;
        }
        u8 blocks[8192];
        if (vq)
            for (unsigned i = 0; i < 1024; ++i)
                std::memcpy(blocks + 8*i, bytes + 8*bytes[2048+i], 8);
        m.pixels.init(m.side, m.side);
        directx::pvrTexInfo[Pixel565].TW32(&m.pixels, vq ? blocks : bytes, m.side, m.side);
    }
    return true;
}

bool bindCockpitTextures(PolyParam* draws) {
    const auto context = DX11Context::Instance();
    if (!context || !context->getDevice()) return false;
    ID3D11Device* device = context->getDevice();
    for (auto& m : materials) {
        auto& p = draws[m.surface];
        p = draws[dash];
        p.count = 0; // A turn can put this entire material behind the eye.
        // The pillar mirrors horizontally. The long cage tube repeats
        // vertically, while the glass, brackets and cable use clamped UVs.
        p.tsp.TexU = p.tsp.TexV = m.side == 64 ? 3 : 2;
        p.tsp.FlipU = m.surface == pillar;
        p.tsp.FlipV = 0;
        p.tsp.ClampU = m.surface != pillar;
        p.tsp.ClampV = m.surface != pillar && m.surface != cage;
        p.tcw.full = 0;
        p.tcw.PixelFmt = Pixel565;
        if (device != uploadedTo) {
            m.texture = std::make_unique<DX11Texture>(p.tsp, p.tcw);
            m.texture->tex_type = TextureType::_8888;
            m.texture->UploadToGPU(m.side, m.side, reinterpret_cast<u8*>(m.pixels.data()), false);
        }
        p.texture = m.texture.get();
    }
    uploadedTo = device;
    return true;
}
} // namespace f355::graphics
