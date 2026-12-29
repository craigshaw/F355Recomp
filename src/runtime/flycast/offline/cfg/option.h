// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Private include for the offline target's renderer and sound sources.
// Keep the names read by the pinned backends, without the host option
// registry, per-game overrides, serialization or filesystem access.
#include "types.h"
#include "hw/maple/maple_cfg.h"
#include "../../../av/pacing.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace config {
// The desktop also updates resolution, VSync and volume while play is stopped.
inline RenderType RendererType = RenderType::DirectX11;
inline int RenderResolution = 480;
inline bool VSync = true;

struct Volume {
    float gain = 1.f;
    float dbPower() const { return gain; }
    void set(int percent) {
        // Preserve the reference mixer curve, including its fade below 10%.
        gain = std::min(std::exp(4.605f * float(percent) / 100.f) / 100.f, 1.f);
        if (percent < 10) gain *= percent / 10.f;
    }
};
inline Volume AudioVolume;
inline constexpr char AudioBackend[] = "auto";
inline constexpr int AudioBufferSize = 2822;
inline const auto& LimitFPS = f355::av::paceOutput;
inline constexpr bool DSPEnabled = false, VmuSound = false, GGPOEnable = false;

inline constexpr bool ThreadedRendering = true, DelayFrameSwapping = true;
inline constexpr int AutoSkipFrame = 0, SkipFrame = 0, ScreenStretching = 100;
inline constexpr bool Widescreen = false, SuperWidescreen = false, Rotate90 = false;
inline constexpr bool Clipping = true, Fog = true, ModifierVolumes = true;
inline constexpr bool EmulateFramebuffer = false, RenderToTextureBuffer = false;
inline constexpr bool IntegerScale = false, LinearInterpolation = true, UseMipmaps = true;
inline constexpr bool PerStripSorting = false, NativeDepthInterpolation = false;
inline constexpr bool TranslucentPolygonDepthMask = false, FixUpscaleBleedingEdge = true;
inline constexpr float ExtraDepthScale = 1.f;
inline constexpr int TextureUpscale = 1, AnisotropicFiltering = 1, TextureFiltering = 0;
inline constexpr int MaxFilteredTextureSize = 256, MaxThreads = 3, PerPixelLayers = 32;
inline constexpr int64_t PixelBufferSize = 512_MB;
inline constexpr bool DumpTextures = false, OpenGlChecks = false, FloatVMUs = false;
inline constexpr int CrosshairSize = 40;
inline constexpr std::array<int, 4> CrosshairColor{};
inline constexpr std::array<MapleDeviceType, 4> MapleMainDevices{
    MDT_SegaController, MDT_None, MDT_None, MDT_None
};
} // namespace config
