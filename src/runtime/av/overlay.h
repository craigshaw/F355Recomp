// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cmath>
#include <SDL.h>
#include "../presentation/frame_rate.h"
#include "ui/mainui.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <cstdio>

namespace {
bool checking = false, showCounter = false;
f355::presentation::FrameRate meter;

void displayCounter(bool enabled) {
    showCounter = enabled;
    meter = {SDL_GetTicks(), MainFrameCount};
}

// The SDL event pump and the overlay run on the main render thread.
// Position relative to the window, including any 4:3 letterboxing.
void drawCounter(ImGuiContext*, ImGuiContextHook*) {
    if (!showCounter) return;
    meter.update(SDL_GetTicks(), MainFrameCount);
    char text[24] = "-- FPS";
    if (meter.ready) std::snprintf(text, sizeof(text), "%.1f FPS", meter.fps);

    const auto screen = ImGui::GetIO().DisplaySize;
    const float size = ImGui::GetFontSize();
    const float margin = std::ceil(size * .65f), pad = std::ceil(size * .35f);
    auto font = ImGui::GetFont();
    const auto extent = font->CalcTextSizeA(size, FLT_MAX, 0.f, text);
    const ImVec2 origin(screen.x - margin - pad * 3 - extent.x, margin);
    const ImVec2 corner(screen.x - margin, margin + extent.y + 2 * pad);
    auto draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(origin, corner, IM_COL32(17, 18, 21, 211), 4.f);
    draw->AddRectFilled({origin.x, origin.y + 3}, {origin.x + 3, corner.y - 3},
                        IM_COL32(233, 36, 35, 255));
    draw->AddText(font, size, {origin.x + pad * 1.5f, origin.y + pad},
                  IM_COL32(255, 255, 255, 255), text);
}
void attachOverlay() {
    if (checking) return;
    ImGuiContextHook hook;
    hook.Type = ImGuiContextHookType_EndFramePre;
    hook.Callback = drawCounter;
    ImGui::AddContextHook(ImGui::GetCurrentContext(), &hook);
    displayCounter(showCounter);
}
} // namespace
