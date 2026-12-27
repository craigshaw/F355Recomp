// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
// Renderer_if.cpp uses Sh4cntx only to restore rounding after a synchronous
// callback. Expose that single operation. Any other access must fail to build.
#include "hw/sh4/sh4_if.h"
namespace f355::device { void restoreRounding(); }
namespace f355::video {
struct Rounding {
    void restoreHostRoundingMode() const { device::restoreRounding(); }
};
}
#undef Sh4cntx
#define Sh4cntx (::f355::video::Rounding{})

// Private to Renderer_if.cpp. Its single-thread presentation branch can
// request a stop, but it cannot obtain an executor or own any CPU state.
#include "../../app/events.h"
#include "f355_executor.h"
namespace {
struct RenderSession {
    void vblank() const { f355::events().publish(f355::Event::VBlank); }
    const RenderSession* getSh4Executor() const { return this; }
    void Stop() const { f355::execution::stop(); }
};
constexpr RenderSession emu{};
}
