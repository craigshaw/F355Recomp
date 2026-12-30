// SPDX-License-Identifier: GPL-2.0-or-later
#ifdef F355_BACKEND
#include "../../av/cockpit_textures.h"
#include "../../av/display.h"
#include "../../av/graphics.h"
#include "../../presentation/cockpit.h"
#include "../../presentation/look_behind.h"
#else
#include "f355_device.h"
#include "hw/sh4/sh4_mem.h"
#endif
#include "../../presentation/aspect.h"
#include "hw/pvr/ta.h"
#include "rend/transform_matrix.h"
#include <nowide/cstdlib.hpp>
#include <atomic>
#include <vector>

namespace {
using f355::presentation::View;
struct Camera { View view; int yaw; };
std::atomic<Camera> track{Camera{View::original, 0}};
thread_local View frameView = View::original;

#ifdef F355_BACKEND
// Keep the main camera's world and remove the mirror cutout and overlays.
bool layoutLook(rend_context& scene) {
    using f355::presentation::Mirror;
    const auto& opaque = scene.global_param_op;
    auto hasDraw = [&](unsigned clip) {
        return std::any_of(opaque.begin(), opaque.end(), [clip](const PolyParam& p) {
            return p.tileclip == clip && p.count > 2 && p.isp.DepthMode != 0;
        });
    };
    if (!hasDraw(Mirror::reflection) || !hasDraw(Mirror::world)) return false;
    // Sorted translucent triangles have their own draw counts. Preserve
    // list indices and cumulative pass boundaries.
    for (auto& tri : scene.sortedTriangles)
        if (scene.global_param_tr[tri.polyIndex].tileclip != Mirror::world) tri.count = 0;
    for (auto* list : {&scene.global_param_op, &scene.global_param_pt, &scene.global_param_tr}) {
        for (auto& p : *list) {
            if (p.tileclip != Mirror::world) {
                p.count = 0;
                continue;
            }
            p.tileclip = 0;
        }
    }
    for (auto& p : scene.global_param_mvo)
        if (p.tileclip == Mirror::world) p.tileclip = 0;
    return true;
}

void layoutCockpit(rend_context& scene, View view, int yaw = 0) {
    using namespace f355::presentation::cockpit;
    // DX11 merges the strips within each opaque material, inserting
    // restarts and occasional repeated indices to preserve winding.
    constexpr unsigned counts[] = {96, 47, 68, 66};
    constexpr unsigned materials[] = {0x2009a46d, 0x2009a452, 0x20080440, 0x200ca462};
    auto& indices = scene.idx;
    if (interior.empty() || scene.render_passes.empty()) return;
    auto& opaque = scene.global_param_op;
    PolyParam* originalDraws[raceSurfaces]{};
    unsigned part = 0, base = 0;
    for (auto& p : opaque) {
        if (!p.count) continue;
        if (p.tileclip != f355::presentation::Mirror::world ||
            (!yaw && p.count != counts[part]) || p.tsp.full != materials[part]) {
            if (part) return;
            continue;
        }
        if (p.first > indices.size() || p.count > indices.size() - p.first) return;
        if (!part) base = indices[p.first];
        if (!yaw) {
            auto next = base + offsets[part];
            for (unsigned i = 0; i < p.count; ++i) {
                auto index = indices[p.first + i];
                if (index == next) ++next;
                else if (index != ~0u && index != next - 1) return;
            }
            if (next != base + offsets[part+1]) return;
        }
        originalDraws[part++] = &p;
        if (part == raceSurfaces) break;
    }
    if (part != raceSurfaces) return;
    const auto after = static_cast<unsigned>(originalDraws[dash] - opaque.data()) + 1;
    if (scene.render_passes.back().op_count < after) return;
    PolyParam draws[surfaces];
    for (unsigned i = 0; i < raceSurfaces; ++i) draws[i] = *originalDraws[i];
    if (!f355::graphics::bindCockpitTextures(draws)) return;

    // Rebuild the cockpit ranges. DX11 uses a repeated first
    // index to reverse a strip. Keep the original vertices for any other
    // passes, notably the separately sorted vent and decal draws.
    Surface last = surfaces;
    auto append = [&](Surface surface, const Vertex* strip, unsigned count, bool reverse) {
        auto& p = draws[surface];
        if (surface != last) {
            const auto original = p.first;
            p.first = static_cast<unsigned>(indices.size());
            if (surface == paint) {
                // Keep the racing livery. Drop BODY_CKP's passenger
                // strips 0, 7 and 10, plus the first triangle of strip 6.
                // Repeat its centre vertex to preserve the strip winding.
                for (unsigned i = 0; i < p.count; ++i) {
                    const unsigned index = indices[original+i];
                    const unsigned v = index - base;
                    if (!yaw && (v < 4 || (v >= 48 && v <= 50) || (v >= 57 && v <= 62))) continue;
                    indices.push_back(!yaw && v == 35 ? base+36 : index);
                }
                indices.push_back(~0u);
            }
            last = surface;
        } else {
            indices.push_back(~0u);
        }
        const auto first = static_cast<unsigned>(scene.verts.size());
        if (reverse) indices.push_back(first);
        for (unsigned i = 0; i < count; ++i)
            indices.push_back(first + i);
        scene.verts.insert(scene.verts.end(), strip, strip + count);
        p.count = static_cast<unsigned>(indices.size()) - p.first;
    };
    if (yaw) {
        Vertex source[raceSurfaces];
        for (unsigned i = 0; i < raceSurfaces; ++i) {
            const auto index = indices[draws[i].first];
            if (index >= scene.verts.size()) return;
            source[i] = scene.verts[index];
        }
        const float fx = 686.32f * (view == View::superwide ? .375f : view == View::wide ? .75f : 1.f);
        if (!projectSide(sideInterior, scene.verts, indices.data()+draws[paint].first,
                         draws[paint].count, yaw > 0, fx, source, append)) return;
    } else if (!project(interior, scene.verts, base, append)) return;

    // Insert the extra opaque materials immediately after the dashboard
    // in its own pass. Pass end offsets are cumulative. Insertion can
    // invalidate all originalDraws pointers, so update those first.
    for (unsigned i = 0; i < raceSurfaces; ++i) *originalDraws[i] = draws[i];
    const unsigned end = yaw ? surfaces : door;
    opaque.insert(opaque.begin() + after, draws + raceSurfaces, draws + end);
    for (auto& pass : scene.render_passes)
        if (pass.op_count >= after) pass.op_count += end - raceSurfaces;
}
#endif

// Consume the decoded draw lists only. A sorted translucent parameter's
// original range is not a range in the final index buffer.
void layoutHudDraws(rend_context& scene, bool superwide) {
    using namespace f355::presentation;
    std::vector<bool> moved(scene.verts.size());
    CourseMap course;
    std::vector<unsigned> mapVertices;
    auto adjust = [&](const PolyParam& poly, unsigned first, unsigned count) {
        const auto clip = poly.tileclip;
        if (!CourseMap::matches(clip, poly.tsp.full)
            && !(superwide && (clip == Mirror::reflection || clip == Radar::window))) return;
        if (first > scene.idx.size() || count > scene.idx.size() - first) return;
        for (unsigned i = 0; i < count; ++i) {
            const auto index = scene.idx[first + i];
            if (index >= moved.size() || moved[index]) continue; // restart or shared vertex
            auto& v = scene.verts[index];
            if (clip == Mirror::reflection) v.x = Mirror::x(v.x);
            else if (clip == Radar::window) Radar::place(v);
            else {
                course.include(poly.tsp.full, v);
                mapVertices.push_back(index);
            }
            moved[index] = true;
        }
    };
    for (const auto& tri : scene.sortedTriangles)
        adjust(scene.global_param_tr[tri.polyIndex], tri.first, tri.count);
    for (auto* list : {&scene.global_param_op, &scene.global_param_pt, &scene.global_param_tr}) {
        const bool sorted = list == &scene.global_param_tr && !scene.sortedTriangles.empty();
        for (auto& poly : *list) {
            if (!sorted) adjust(poly, poly.first, poly.count);
            if (superwide) poly.tileclip = Radar::clip(Mirror::clip(poly.tileclip));
        }
    }
    course.place(scene.verts, mapVertices, superwide);
}
}

#ifdef F355_BACKEND
void f355::graphics::aspect(presentation::View view, int headYaw) {
    track = Camera{view, headYaw};
}
#else
// Called on the emulation thread at scanout. The renderer never reads RAM.
void f355SelectAspect() {
    static const bool enabled = [] {
        const char* option = nowide::getenv("F355_GAME_WIDESCREEN");
        return option && !std::strcmp(option, "1");
    }();
    track = Camera{enabled ? f355::presentation::selectView(f355::device::ram(), RAM_SIZE) : View::original, false};
}
#endif

// Only the two call sites in the standard DX11 renderer are redirected.
void f355Parse(TA_context* ctx, bool restart) {
    ta_parse(ctx, restart);
    auto& scene = ctx->rend;
    if (scene.isRTT) return;
    const auto [view, yaw] = track.load();
#ifdef F355_BACKEND
    if (yaw && yaw != f355::presentation::HeadLook::rear && restart)
        layoutCockpit(scene, view, yaw);
    const bool looking = yaw && layoutLook(scene);
#else
    constexpr bool looking = false;
#endif
    const bool wide = !looking && f355::presentation::layoutRace(scene.verts.data(), scene.verts.size(),
        view != View::original, view == View::superwide);
    frameView = wide || looking ? view : View::original;
#ifdef F355_BACKEND
    if (!looking && frameView == View::superwide && restart) layoutCockpit(scene, view);
    // The fixed three-view comparison is independent of the test window.
    const bool comparison = f355::presentation::cameraCheckHeight == 720;
    if (comparison || frameView == View::superwide) {
        scene.framebufferHeight = comparison ? 720 : f355::display::superwideHeight(scene.framebufferHeight);
        scene.framebufferWidth = f355::presentation::renderWidth(frameView, scene.framebufferHeight);
    }
#endif
    if (wide) layoutHudDraws(scene, frameView == View::superwide);
}

float f355OutputAspect() {
    if (frameView == View::superwide) return 32.f / 9.f;
    return frameView == View::wide ? 16.f / 9.f : getOutputFramebufferAspectRatio();
}
