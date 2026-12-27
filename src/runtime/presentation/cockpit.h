// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <utility>
#include <vector>

namespace f355::presentation::cockpit {

// The first four surfaces use the opaque BODY_CKP and INNER_CKP draws.
// The remaining materials are only present on H_ADV_INNER.
enum Surface { paint, trim, surround, dash, pillar, mount, cage, cable, collars, glass, surfaces };
inline constexpr unsigned raceSurfaces = pillar;
inline constexpr unsigned offsets[] = {0, 81, 119, 171, 225};

struct Position {
    float x, y, z;
    Position operator-(Position b) const { return {x-b.x, y-b.y, z-b.z}; }
    Position operator+(Position b) const { return {x+b.x, y+b.y, z+b.z}; }
    Position operator*(float k) const { return {x*k, y*k, z*k}; }
    float dot(Position b) const { return x*b.x + y*b.y + z*b.z; }
    Position cross(Position b) const { return {y*b.z-z*b.y, z*b.x-x*b.z, x*b.y-y*b.x}; }
    float length() const { return std::sqrt(dot(*this)); }
};

// Three non-collinear points shared by the two models. This also removes
// the vertical offset between them without assuming a fixed camera pose.
struct Frame {
    Position origin, across, forward, normal;
    Frame(Position a, Position b, Position c) : origin(a) {
        across = b-a;
        normal = across.cross(c-a);
        across = across * (1 / across.length());
        normal = normal * (1 / normal.length());
        forward = normal.cross(across);
    }
    Position local(Position p) const {
        auto d = p-origin;
        return {d.dot(across), d.dot(forward), d.dot(normal)};
    }
    Position place(Position p) const {
        return origin + across*p.x + forward*p.y + normal*p.z;
    }
};

struct Corner {
    Position point;
    float u, v;
};
struct Strip {
    Surface surface;
    bool reverse;
    std::vector<Corner> corners;
};
using Model = std::vector<Strip>;
inline Model interior;

// USA OBJ.000.car_pol.bin, object 31 (H_ADV_INNER). File offsets below
// refer to the installed object, never to guest RAM or the texture cache.
inline constexpr unsigned start = 0x2a140, end = 0x39ab0;

inline Model decode(std::string_view data) {
    if (data.size() != end-start) return {};
    auto word = [&](unsigned at) {
        std::uint32_t value;
        std::memcpy(&value, data.data() + (at-start), sizeof(value));
        return value;
    };
    auto position = [&](unsigned at) {
        Position p;
        std::memcpy(&p, data.data() + (at-start), sizeof(p));
        return p;
    };
    const auto heel = position(0x30700), rim = position(0x2fda0), nose = position(0x388d0);
    if (!((rim-heel).cross(nose-heel).length() > .5f)) return {};
    const Frame model(heel, rim, nose);
    Model result;
    auto read = [&](Surface surface, unsigned at, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            if (at > end-8) return false;
            auto type = word(at), n = word(at+4);
            if ((type & 0x18) != 0x10 || n < 3 || n > 32) return false;
            Strip strip{surface, bool(type & 1)};
            at += 8;
            for (unsigned j = 0; j < n; ++j) {
                if (at > end-8) return false;
                // A repeat record points back from the end of its two
                // words to an earlier 32-byte position, normal and UV.
                const bool repeat = word(at) >> 28 == 5;
                const unsigned vertex = repeat ? at+8+word(at+4) : at;
                if (vertex < start || vertex > end-32 || vertex > at) return false;
                Corner c{model.local(position(vertex))};
                std::memcpy(&c.u, data.data() + (vertex-start+24), 2*sizeof(float));
                strip.corners.push_back(c);
                at += repeat ? 8 : 32;
            }
            result.push_back(std::move(strip));
        }
        return true;
    };
    // Take only the passenger end of the painted cowl (section 36).
    // Strip 10 crosses the centre seam after its first triangle.
    if (!read(paint, 0x38000, 2) || !read(paint, 0x38198, 2) ||
        !read(paint, 0x383f8, 2) || !read(paint, 0x38618, 1)) return {};
    result.back().corners.resize(3);
    if (!read(paint, 0x386d0, 5) || !read(paint, 0x38d08, 1) ||
        !read(paint, 0x38f88, 1)) return {};

    // Driver's mirror housing and stalk (37) share the live paint.
    if (!read(paint, 0x39260, 2) || !read(paint, 0x39418, 3) ||
        !read(paint, 0x39848, 1)) return {};

    // Bright trim (16), windscreen surround (0), upper sun strip (3),
    // dashboard (7), A-pillars (9) and mirror mounts (12).
    if (!read(trim, 0x2fbe8, 18) ||
        !read(surround, 0x2a1a8, 9) || !read(surround, 0x2ba50, 5) ||
        !read(dash, 0x2d098, 17) || !read(pillar, 0x2e048, 4) ||
        !read(mount, 0x2f328, 2)) return {};

    // Front cage crossbar, driver's upright and its two joints (17–19),
    // attached cable (20), two collars (21) and static mirror face (35).
    if (!read(cage, 0x30a68, 3) || !read(cage, 0x31100, 2)) return {};

    // The driver's roof rail crosses the eye plane. Keep its front end
    // where it meets the upright. Each pair of triangles runs rear, front,
    // rear, front. Clip all three crossing edges, including the diagonal,
    // so the visible section retains the model's UV interpolation.
    auto rail = std::move(result.back());
    result.pop_back();
    if (rail.corners.size() != 18) return {};
    auto cut = [](Corner front, Corner rear) {
        // The first fifth (~11 cm) extends above the top of the view.
        constexpr float t = .2f;
        return Corner{front.point + (rear.point-front.point)*t,
                      front.u + (rear.u-front.u)*t, front.v + (rear.v-front.v)*t};
    };
    for (unsigned i = 0; i < 16; i += 2) {
        const auto* p = rail.corners.data() + i;
        result.push_back({cage, rail.reverse, {cut(p[1],p[0]), p[1], cut(p[1],p[2]),
                                                p[3], cut(p[3],p[2])}});
    }
    if (!read(cage, 0x319b0, 3) || !read(cable, 0x32510, 14) ||
        !read(collars, 0x33dd0, 24) || !read(glass, 0x37ea8, 1)) return {};
    return result;
}

template<class Vertex, class Emit>
bool project(const Model& model, const std::vector<Vertex>& vertices, std::size_t base, Emit emit) {
    if (model.empty() || base > vertices.size() || vertices.size()-base < offsets[raceSurfaces]) return false;
    auto get = [&](unsigned i) { return vertices[base+i]; };
    const auto nose = get(53), heel = get(52), rim = get(117);
    auto joined = [](Vertex a, Vertex b) {
        return std::abs(a.x-b.x) < .01f && std::abs(a.y-b.y) < .01f && std::abs(a.z-b.z) < .0001f;
    };
    if (!(std::abs(nose.u - .46032f) < .0001f && std::abs(nose.v - .93684f) < .0001f &&
          std::abs(heel.u - .44999f) < .0001f && std::abs(heel.v - .94333f) < .0001f &&
          nose.z > 1.15f && nose.z < 1.55f && heel.z > 1.5f && heel.z < 2.2f &&
          rim.x > 560 && rim.x < 630 && rim.z > 1 && rim.z < 1.3f &&
          joined(heel, get(123)) && joined(rim, get(35)) &&
          joined(get(118), get(151)) && joined(get(155), get(186)))) return false;

    // Undo the anamorphic 640 x 480 projection at three original vertices.
    // In camera space +Y is down and +Z is forward.
    constexpr float fy = 686.32f, fx = fy * 3 / 8;
    auto camera = [&](unsigned index) {
        const auto v = get(index);
        return Position{(v.x-320)/(fx*v.z), (v.y-240)/(fy*v.z), 1/v.z};
    };
    const auto a = camera(52), b = camera(36), c = camera(12);
    if (!(std::abs((b-a).length()-.83f) < .01f && std::abs((c-a).length()-1.32f) < .01f &&
          std::abs((b-c).length()-.995f) < .01f)) return false;
    const Frame frame(a,b,c);
    // The caller may grow both vertex and index arrays. Keep copies of
    // the live material colours and avoid keeping references into them.
    const Vertex source[] = {nose, get(117), get(119), get(171)};
    for (const auto& strip : model) {
        Vertex points[32];
        unsigned count = 0;
        for (auto corner : strip.corners) {
            const auto p = frame.place(corner.point);
            auto& v = points[count++];
            v = source[strip.surface < raceSurfaces ? strip.surface : dash];
            v.z = 1 / p.z;
            v.x = 320 + fx*p.x*v.z;
            v.y = 240 + fy*p.y*v.z;
            v.u = corner.u;
            v.v = corner.v;
        }
        emit(strip.surface, points, count, strip.reverse);
    }
    return true;
}
} // namespace f355::presentation::cockpit
