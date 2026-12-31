// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../src/runtime/presentation/aspect.h"
#include "../../src/runtime/presentation/cockpit.h"
#include "../../src/runtime/presentation/frame_rate.h"
#include "../../src/runtime/presentation/look_behind.h"
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

using namespace f355::presentation;
struct Vertex { float x, y, z; };
void check(bool ok) { if (!ok) throw std::runtime_error("aspect check failed"); }

void hudTest() {
    Vertex v[] = {
        {200,438,50}, {304,438,50}, {200,334,50}, {304,334,50},
        {335,438,50}, {439,438,50}, {335,334,50}, {439,334,50},
        {16,64,50}, {144,64,50}, {16,32,50}, {144,32,50},
        {16,180,50}, {32,180,50}, {16,164,50}, {32,164,50},
        {272,96,50}, {336,96,50}, {272,32,50}, {336,32,50},
        {413,157,50}, {477,157,50}, {412.99997f,28.999998f,50}, {477,29,50},
        {312,428,10}, {328,428,10}, {312,340,10}, {328,340,10},
        {312,356,50}, {328,356,50}, {312,340,50}, {328,340,50},
        {48,432,50}, {80,432,50}, {48,400,50}, {80,400,50},
        {452,448,50}, {516,448,50}, {452,400,50}, {516,400,50},
        {160,202,100}, {320,202,100}, {160,138,100}, {320,138,100},
        {252,386,100}, {260,388,100}, {220,372,100}, {228,374,100},
        {368,60,2}, {480,225,3.333333f}, {16,40,50}
    };
    const auto count = sizeof(v)/sizeof(*v);
    auto missing = std::vector<Vertex>(v, v + count);
    missing[7].y += 2;
    check(layoutRace(missing.data(), count, true, true));
    check(missing[8].x == 206 && missing[12].y == 180); // 4:3 fallback
    check(layoutRace(v, count, true, true));
    check(v[0].x == 260 && v[0].y == 452 && v[5].x == 379.5f);
    check(v[8].x == 32 && v[9].x == 80 && v[12].x == 136 && v[14].y == 32);
    check(nearValue(v[16].x, Radar::grid(272)) && v[17].x == 272);
    check(v[20].x == 318.5f && nearValue(v[22].x, v[20].x));
    check(v[24].x == 317 && v[25].x == 323 && v[26].y == 354);
    check(v[28].x == v[24].x && v[30].y == v[26].y);
    check(v[32].x == 211 && v[32].y == 442 && v[36].x == 388 && v[36].y == 458);
    check(v[40].x == 260 && v[41].x == 320 && v[40].y == 202);
    check(v[44].x == 286 && v[44].y == 400); // needle still at dial centre
    check(v[48].x == 368 && v[49].x == 480 && v[50].x == 16); // world and incomplete strip

    Vertex pause[] = {
        {220,258,111.11111f}, {420,258,111.11111f}, {220,150,111.11111f}, {420,150,111.11111f},
        {260,218,125}, {276,218,125}, {260,202,125}, {276,202,125}
    };
    layoutSuperwideSprites(pause, 8);
    check(pause[0].x == 282.5f && pause[1].x == 357.5f && pause[0].y == 258);
    check(pause[4].x == 297.5f && pause[5].x == 303.5f && pause[4].y == 218);

    check(Mirror::x(416) == 320 && Mirror::x(608) == 416);
    check(Mirror::clip(0x2004148d) == 0x2004130a && Mirror::clip(0x3004148d) == 0x3004130a);
    check(Radar::clip(0x200412c9) == 0x20041208);
    check(Mirror::clip(Radar::window) == Radar::window && Radar::clip(Mirror::world) == Mirror::world);
    check(Radar::grid(288) == 256 && Radar::grid(384) == 288);
    Vertex road{414,32,2.f}, car{336,64,2.0012007f};
    Radar::place(road);
    Radar::place(car);
    check(road.x == 350 && road.y == 32 && car.x == 272 && car.y == 64);
    // The cockpit can cover the whole window under braking. Keep both
    // layers ahead of the near plane, but behind the painted grid.
    check(5.f < road.z && road.z < car.z && car.z < v[16].z && v[16].z == 50);
}

void trainingTimesTest() {
    // Training omits the position block. LAP and TOTAL begin 92 units
    // higher than in Race. The last split crosses the Race column boundary.
    const Vertex panel[] = {
        {16,176,50}, {32,176,50}, {16,152,50}, {32,152,50},
        {144,176,50}, {160,176,50}, {144,152,50}, {160,152,50},
        {16,156,50}, {32,156,50}, {16,132,50}, {32,132,50},
        {16,96,50}, {72,96,50}, {16,72,50}, {72,72,50},
        {182,96,50}, {198,96,50}, {182,72,50}, {198,72,50},
        {16,48,50}, {64,48,50}, {16,32,50}, {64,32,50},
        {96,64,50}, {112,64,50}, {96,32,50}, {112,32,50},
        {199,304,50}, {327,304,50}, {199,176,50}, {327,176,50}
    };
    for (bool driving : {false, true}) {
        std::vector<Vertex> scene;
        if (driving) scene = {
            {200,438,50}, {304,438,50}, {200,334,50}, {304,334,50},
            {335,438,50}, {439,438,50}, {335,334,50}, {439,334,50}
        };
        const auto first = scene.size();
        scene.insert(scene.end(), std::begin(panel), std::end(panel));
        auto wide = scene;
        check(layoutRace(wide.data(), wide.size(), true, false));
        check(wide[first].x == (driving ? 16 : 92) && wide[first].y == 176);
        // A Race LAP header and a Training TOTAL do not form a panel.
        auto mixed = scene;
        for (unsigned i = 20; i < 24; ++i) mixed[first + i].y += 92;
        check(layoutRace(mixed.data(), mixed.size(), true, true));
        check(mixed[first].x == (driving ? 136 : 206));
        check(layoutRace(scene.data(), scene.size(), true, true));
        for (unsigned i = 0; i < 28; ++i) {
            const auto& v = scene[first + i];
            check(v.x == (driving ? 32 : 64) + (panel[i].x - 16) * 0.375f);
            check(v.y == panel[i].y);
        }
        if (!driving) check(scene[first + 28].x == 274.625f); // centred graphics
    }
}

void mapTest() {
    struct Point { float x, y, z; std::uint8_t col[4] = {109,154,189,101}; };
    check(CourseMap::matches(Mirror::window, 0x941804c0));
    check(CourseMap::matches(Mirror::window, 0x20080440));
    check(!CourseMap::matches(Mirror::world, CourseMap::outline));
    check(!CourseMap::matches(Radar::window, CourseMap::markers));
    check(!CourseMap::matches(Mirror::window, 0x949004e4));
    for (float z : {3.353454f, 3.358522f, 3.373819f, 3.378379f, 3.3840945f, 3.3898306f}) {
        // Markers arrive before the outline. The leader does not affect its bounds.
        CourseMap map;
        Point v[] = {{350,310,z}, {410,310,z}, {300,210,3.333275f}, {400,410,3.333382f}};
        const unsigned indices[] = {0,1,2,3};
        for (auto i : {0,1}) map.include(CourseMap::markers, v[i]);
        map.place(v, indices, true);
        check(v[0].x == 350 && v[0].y == 310);
        for (auto i : {2,3}) map.include(CourseMap::outline, v[i]); // Long Beach depth range
        map.place(v, indices, true);
        check(v[0].x == 552 && v[0].y == 144 && v[0].col[3] == 101);
        check(nearValue(v[1].x, 602.4f) && v[1].y == 144);
        check(v[2].x == 510 && v[2].y == 60 && v[2].col[3] == 192);
        check(v[3].x == 594 && v[3].y == 228 && v[3].col[3] == 192);
    }

    CourseMap wide;
    const unsigned indices[] = {0,1};
    Point v[] = {{480,225,3.333333f}, {500,350,3.361345f}};
    wide.include(CourseMap::outline, v[0]);
    wide.include(CourseMap::markers, v[1]);
    const auto player = v[1];
    wide.place(v, indices, false);
    check(v[0].x == 547 && v[0].y == 163 && v[0].col[3] == 101);
    check(v[1].x == 562 && v[1].y == 256.75f);
    v[0] = {650,550,3.333333f};
    v[1] = player;
    wide.include(CourseMap::outline, v[0]);
    wide.place(v, indices, false);
    check(v[0].x == 628 && v[0].y == 388);
    check(v[0].x - v[1].x == 112.5f && v[0].y - v[1].y == 150);

    // A bad endpoint must leave the entire draw in its original position.
    wide.include(CourseMap::outline, Point{501,355,2});
    v[1] = player;
    wide.place(v, indices, true);
    check(v[1].x == player.x && v[1].y == player.y);
}

void raceMessageTest() {
    for (bool superwide : {false, true}) for (float y : {132.f, 172.f}) {
        Vertex v[] = {
            {200,438,50}, {304,438,50}, {200,334,50}, {304,334,50},
            {335,438,50}, {439,438,50}, {335,334,50}, {439,334,50},
            {191.99998f,y,50}, {320,y,50}, {192,y-32,50}, {320,y-32,50},
            {320,y,50}, {448,y,50}, {320,y-32,50}, {448,y-32,50}
        };
        check(!layoutRaceMessage(v + 8, 7, 0.375f));
        v[15].z = 100;
        check(!layoutRaceMessage(v + 8, 8, 0.375f) && v[8].x == 191.99998f);
        v[15].z = 50;
        check(layoutRace(v, 16, true, superwide));
        const float half = superwide ? 48.f : 96.f;
        check(nearValue(v[8].x, 320 - half) && v[15].x == 320 + half);
        check(v[9].x == 320 && v[12].x == 320 && v[11].x == v[14].x);
        check(v[8].y == y && v[15].y == y - 32);
    }

    for (bool superwide : {false, true}) {
        Vertex start[] = {
            {200,438,50}, {304,438,50}, {200,334,50}, {304,334,50},
            {335,438,50}, {439,438,50}, {335,334,50}, {439,334,50},
            // STEP ON GAS, followed by all four ROLLING START strips.
            {256,325,50}, {384,325,50}, {256,293,50}, {384,293,50},
            {120,253,50}, {248,253,50}, {120,221,50}, {248,221,50},
            {248,253,50}, {376,253,50}, {248,221,50}, {376,221,50},
            {376,253,50}, {504,253,50}, {376,221,50}, {504,221,50},
            {504,253,50}, {520,253,50}, {504,221,50}, {519.99994f,221,50}
        };
        const float scale = superwide ? 0.375f : 0.75f;
        check(!layoutRaceMessage(start + 12, 15, scale));
        start[27].y = 220;
        check(!layoutRaceMessage(start + 12, 16, scale) && start[12].x == 120);
        start[27].y = 221;
        auto v = std::vector<Vertex>(start, start + 28);
        check(layoutRace(v.data(), v.size(), true, superwide));
        for (unsigned i = 8; i < v.size(); ++i) {
            check(nearValue(v[i].x, 320 + (start[i].x - 320) * scale));
            check(v[i].y == start[i].y);
        }
    }

    for (bool superwide : {false, true}) {
        Vertex prompt[] = {
            {200,438,50}, {304,438,50}, {200,334,50}, {304,334,50},
            {335,438,50}, {439,438,50}, {335,334,50}, {439,334,50},
            {554,141,50}, {586,141,50}, {554,109,50}, {586,109,50}, // countdown
            // CONTINUE? spans two strips, then press Start Button spans three.
            {144,240,50}, {400,240,50}, {144,176,50}, {400,176,50},
            {400,240,50}, {496,240,50}, {400,176,50}, {496,176,50},
            {184,292,50}, {312,292,50}, {184,252,50}, {312,252,50},
            {312,292,50}, {440,292,50}, {312,252,50}, {440,252,50},
            {440,292,50}, {456,292,50}, {440,252,50}, {456,252,50}
        };
        const float scale = superwide ? 0.375f : 0.75f;
        check(!layoutRaceMessage(prompt + 12, 7, scale));
        check(!layoutRaceMessage(prompt + 20, 11, scale));
        prompt[31].y = 253;
        check(!layoutRaceMessage(prompt + 20, 12, scale) && prompt[20].x == 184);
        prompt[31].y = 252;
        auto v = std::vector<Vertex>(prompt, prompt + 32);
        check(layoutRace(v.data(), v.size(), true, superwide));
        for (unsigned i = 8; i < v.size(); ++i) {
            check(nearValue(v[i].x, 320 + (prompt[i].x - 320) * scale));
            check(v[i].y == prompt[i].y);
        }
    }
}

void cockpitTest() {
    using namespace f355::presentation::cockpit;
    Corner corners[] = {{{0,0,0},0,0},{{1,0,.2f},1,0},{{0,1,.2f},0,1}};
    unsigned clipped = 0;
    clipStrip(corners, 3, true, [&](const Corner* polygon, unsigned n, bool reverse) {
        check(n == 4 && reverse);
        for (unsigned i = 0; i < n; ++i) {
            check(polygon[i].point.z >= .0999f && polygon[i].point.x == polygon[i].u &&
                  polygon[i].point.y == polygon[i].v);
            clipped += nearValue(polygon[i].point.z, .1f);
        }
    });
    check(clipped == 2);
    struct Point {
        float x, y, z;
        float u = 0, v = 0;
        std::uint8_t col[4] = {220, 250, 220, 255};
    };
    check(decode({}).empty());
    check(decode(std::string(end-start, 0)).empty());
    // Exercise both a live material and the static glass after a reallocation.
    const std::vector<Corner> tri{{{0,0,0},.1f,.2f}, {{.83f,0,0},.5f,0}, {{0,1,0},1,1}};
    const Model model{{trim, false, tri}, {glass, true, tri}};
    constexpr unsigned base = 7;
    std::vector<Point> points(base + offsets[raceSurfaces]);
    auto v = points.data() + base;
    v[12] = {318.89f,417.43f,.55768f};
    v[36] = {419.39f,387.51f,1.10566f};
    v[52] = v[123] = {133.51f,505.61f,1.7926f,.44999f,.94333f};
    v[53] = {153,453,1.34f,.46032f,.93684f};
    v[35] = v[117] = {588,388,1.112f};
    v[118] = v[151] = {588,391,1.112f};
    v[155] = v[186] = {596,421,1.213f};
    v[171].col[0] = 149;
    auto unexpected = [](Surface, const Point*, unsigned, bool) { check(false); };
    check(!project({}, points, base, unexpected));
    check(!project(model, points, base+1, unexpected));
    check(!project(model, points, points.size()+1, unexpected));
    v[151].x += 1;
    check(!project(model, points, base, unexpected));
    v[151] = v[118];
    v[12].z = .9f;
    check(!project(model, points, base, unexpected));
    v[12].z = .55768f;
    v[53].u += .01f;
    check(!project(model, points, base, unexpected));
    v[53].u = .46032f;
    v[53].x = 161; // movement across the old screen edge is valid
    const auto original = points;
    const auto ref = original.data() + base;
    unsigned emitted = 0;
    check(project(model, points, base, [&](Surface surface, const Point* strip, unsigned count, bool reverse) {
        check(count == 3 && surface == (emitted ? glass : trim) && reverse == (surface == glass));
        check(strip[0].col[0] == (surface == glass ? 149 : 220));
        check(nearValue(strip[0].x, ref[52].x) && nearValue(strip[0].y, ref[52].y));
        check(nearValue(strip[1].x, ref[36].x, .25f) && nearValue(strip[1].y, ref[36].y, .25f));
        check(strip[0].u == .1f && strip[0].v == .2f);
        points.insert(points.end(), strip, strip+count);
        ++emitted;
    }));
    check(emitted == 2 && points.size() == original.size()+6);
    check(!std::memcmp(points.data(), original.data(), original.size()*sizeof(Point)));

    // The game inserts restarts and changes the live indices as the
    // bonnet crosses the near plane. Recover a known camera translation.
    for (bool left : {false, true}) {
        constexpr float fx = 514.74f;
        const auto* wing = left ? leftWing : rightWing;
        std::vector<Point> live(3);
        for (unsigned i = 0; i < 3; ++i) {
            auto p = wing[i].point;
            float z = 1 / (3 + p.z);
            live[i] = {320+fx*p.x*z, 240+686.32f*p.y*z, z, wing[i].u, wing[i].v};
        }
        const unsigned indices[]{1, 1, ~0u, 0, 2};
        check(!projectSide(model, live, indices, 4, left, fx, ref, unexpected));
        check(!projectSide(model, live, indices, 5, !left, fx, ref, unexpected));
        unsigned strips = 0;
        check(projectSide(model, live, indices, 5, left, fx, ref,
            [&](Surface surface, const Point* out, unsigned n, bool reverse) {
                check(n == 3 && reverse == (surface == glass));
                check(nearValue(out[0].x, 320) && nearValue(out[0].y, 240));
                check(nearValue(out[1].x, 320+fx*.83f/3) && nearValue(out[1].z, 1.f/3));
                ++strips;
            }));
        check(strips == 2);
        live[1].x += 100;
        check(!projectSide(model, live, indices, 5, left, fx, ref, unexpected));
    }
}

namespace {
struct Registers { std::uint32_t r[16]{}; };
struct Memory { struct { std::uint8_t* ram; } ctx; };
enum class Status { Applied, Declined };
Status loadYaw(Registers& s, Memory&, bool) {
    if (s.r[0] != 0xaa) return Status::Declined;
    s.r[4] = s.r[1];
    return Status::Applied;
}

void lookTest() {
    std::vector<std::uint8_t> ram(0x300000);
    Memory m{{ram.data()}};
    Registers s{};
    const std::uint32_t camera = 0x0c1bccc0, car = 0x0c2a8454;
    std::memcpy(ram.data()+0x2a83c0, &camera, sizeof(camera));
    s.r[11] = camera;
    s.r[0] = 0xaa;
    auto yaw = [&](bool delay = false) { return cameraYaw<loadYaw>(s, m, delay); };
    auto behind = [](bool held) { return headLook.scanout(true, held, 0, View::wide); };
    check(!behind(true));
    check(yaw() == Status::Applied && !s.r[4]); // exterior
    std::memcpy(ram.data()+0x1bcd40, &car, sizeof(car));
    ++s.r[11];
    check(yaw() == Status::Applied && !s.r[4]); // another camera
    --s.r[11];
    check(yaw(true) == Status::Applied && !s.r[4]);
    s.r[0] = 0;
    check(yaw() == Status::Declined && !behind(true));
    s.r[0] = 0xaa;
    check(yaw() == Status::Applied && s.r[4] == 0xffff8000);
    check(behind(true));
    s.r[1] = 0xffffffff;
    check(yaw() == Status::Applied && s.r[4] == 0x7fff);
    check(behind(false));
    check(yaw() == Status::Applied && s.r[4] == 0xffffffff && !behind(false));
    for (auto view : {View::original, View::wide, View::superwide}) {
        int previous = 0;
        auto step = [&](int side) {
            check(headLook.scanout(true, false, side, view) == previous);
            check(yaw() == Status::Applied && s.r[4] == std::uint32_t(headLook.yaw-1));
            const auto change = headLook.yaw - previous;
            previous = headLook.yaw;
            return change;
        };
        const auto first = step(1);
        check(first > 0 && first < step(1));
        for (int n = 0; n < 20; ++n) check(step(1) >= 0);
        check(!step(1) && previous > 10000);
        for (int n = 0; n < 26; ++n) {
            const auto change = step(-1);
            check(change <= 0 && change > -2000);
        }
        check(!step(-1) && previous < -9000);
        for (int n = 0; n < 22; ++n) check(step(0) >= 0);
        check(!previous);
        step(1);
        step(1);
        check(step(0) < 0 && previous > 0); // a short tap eases home
        check(headLook.scanout(false, false, 0, view) == previous);
        check(!headLook.yaw && !headLook.scanout(true, false, 0, view));
        // Look behind takes priority. A still-held side starts afresh.
        headLook.scanout(true, false, 1, view);
        headLook.scanout(true, true, 1, view);
        check(headLook.yaw == HeadLook::rear);
        headLook.scanout(true, false, 1, view);
        check(headLook.yaw == first);
        headLook.scanout(false, false, 0, view);
    }
}
}

int main() {
    lookTest();
    cockpitTest();
    hudTest();
    trainingTimesTest();
    mapTest();
    raceMessageTest();
    FrameRate counter{1000, 30};
    counter.update(1499, 60);
    check(!counter.ready);
    counter.update(1500, 60);
    check(counter.ready && counter.fps == 60.f);
    counter.update(2250, 90);
    check(counter.fps == 40.f);
    counter = {0xffffff00u, 0xfffffff0u};
    counter.update(244, 14);
    check(counter.ready && counter.fps == 60.f);

    std::vector<std::uint8_t> ram(0x300000);
    auto& option = ram[0x2a8aae];
    const std::uint32_t address = 0x0c2a8aae;
    for (auto offset : {0x46f90, 0x47078, 0x47134, 0x4a804}) {
        check(!selectTrackAspect(ram.data(), ram.size()) && option == 0);
        std::memcpy(ram.data() + offset, &address, sizeof(address));
    }
    check(!selectTrackAspect(ram.data(), 0x2a8aae));
    check(!selectTrackAspect(ram.data(), ram.size()) && option == 0);

    auto store = [&](unsigned offset, auto value) {
        std::memcpy(ram.data() + offset, &value, sizeof(value));
    };
    store(0x2b9bd0, 5u);
    unsigned task = 0x100;
    for (auto callback : {0x0c055ec0u, 0x0c05ab60u, 0x0c049d60u}) {
        check(!trackScene(ram.data(), ram.size()));
        store(0x2bbde4 + (task / 0x100) * 4, 0x0c000000u + task);
        store(task + 0x2c, callback);
        task += 0x100;
    }
    check(trackScene(ram.data(), ram.size()));
    check(!selectTrackAspect(ram.data(), ram.size()) && option == 1);
    store(0x1a3be0, 1.6235412f);
    check(selectTrackAspect(ram.data(), ram.size()) && option == 1);
    for (unsigned scene = 4; scene <= 8; ++scene) {
        store(0x2bc1f0, scene);
        check(!selectTrackAspect(ram.data(), ram.size()) && option == 0);
    }
    store(0x2bc1f0, 0u);
    check(selectTrackAspect(ram.data(), ram.size()) && option == 1);

    DrivingCamera probe;
    auto observe = [&] { return selectView(ram.data(), ram.size(), &probe); };
    auto ratio = [&](unsigned offset) {
        float value;
        std::memcpy(&value, ram.data() + offset, sizeof(value));
        return value;
    };
    store(0x46f32, 0xfc08c71au);
    store(0x47004, 0xfc08c71fu);
    store(0x470d0, 0xfc08c71bu);
    store(0x4a784, 0xfd09c723u);
    store(0x4a818, 4.f/3);
    for (auto offset : {0x46f9c, 0x47084, 0x47140, 0x4a814}) store(offset, 16.f/9);
    store(0x2bbde4 + 16, 0x0c000400u);
    store(0x42c, 0x0c03d420u);
    check(observe() == View::wide && ratio(0x46f9c) == 16.f/9); // wrong player
    // Single Play -> Driving. The rolling start uses the same player task
    // as the cockpit, but the game changes its callback at GO.
    store(0x42c, 0x0c03d1c0u);
    check(observe() == View::wide && ratio(0x46f9c) == 16.f/9); // wrong player
    store(0x410, 0x0c2a40e0u);
    store(0x42c, 0x0c06ed80u); // another task referring to the same car
    check(!canLookAround(ram.data(), ram.size()));
    check(observe() == View::wide && ratio(0x46f9c) == 16.f/9);
    store(0x42c, 0x0c03d1c0u);
    check(selectTrackAspect(ram.data(), ram.size()) && ratio(0x46f9c) == 16.f/9);
    store(0x47140, 0.f);
    check(observe() == View::wide && ratio(0x46f9c) == 16.f/9); // no partial write
    store(0x47140, 16.f/9);
    store(0x47004, 0u);
    check(observe() == View::wide && ratio(0x46f9c) == 16.f/9);
    store(0x47004, 0xfc08c71fu);
    store(0x4a784, 0u);
    check(observe() == View::wide && ratio(0x46f9c) == 16.f/9);
    store(0x4a784, 0xfd09c723u);
    store(0x4a814, 32.f/9); // never adopt a pre-existing change
    check(observe() == View::wide && ratio(0x46f9c) == 16.f/9);
    store(0x4a814, 16.f/9);
    check(observe() == View::wide && option == 1); // wait for the camera
    for (auto offset : {0x46f9c, 0x47084, 0x47140, 0x4a814}) check(ratio(offset) == 32.f/9);
    check(ratio(0x4a818) == 4.f/3);
    store(0x1a3be0, 3.2470824f);
    check(observe() == View::superwide && option == 1);
    store(0x42c, 0x0c03d420u);
    check(observe() == View::superwide && ratio(0x4a814) == 32.f/9);
    check(canLookAround(ram.data(), ram.size()));
    store(0x2bc1f0, 13u);
    for (auto callback : {0x0c041460u, 0x0c041680u}) { // Start at CONTINUE?
        store(0x42c, callback);
        check(observe() == View::superwide && !canLookAround(ram.data(), ram.size()));
        store(0x410, 0u);
        bool player = false;
        check(trackScene(ram.data(), ram.size(), &player) && !player);
        store(0x410, 0x0c2a40e0u);
    }
    store(0x42c, 0x0c03d420u);
    check(observe() == View::superwide && canLookAround(ram.data(), ram.size()));
    store(0x2bc1f0, 5u);
    check(!canLookAround(ram.data(), ram.size()));
    store(0x2bc1f0, 0u);
    // F10 during the same race. No partial restoration on a mismatch.
    store(0x4a814, 0.f);
    check(!switchView(ram.data(),ram.size(),View::wide,probe));
    check(ratio(0x46f9c) == 32.f/9 && option == 1);
    store(0x4a814, 32.f/9);
    check(switchView(ram.data(),ram.size(),View::wide,probe));
    for (auto offset : {0x46f9c, 0x47084, 0x47140, 0x4a814}) check(ratio(offset) == 16.f/9);
    store(0x1a3be0, 1.6235412f);
    check(selectTrackAspect(ram.data(),ram.size()) && option == 1);
    check(switchView(ram.data(),ram.size(),View::original,probe) && option == 0);
    check(switchView(ram.data(),ram.size(),View::superwide,probe));
    store(0x1a3be0, 3.2470824f);
    check(observe() == View::superwide && option == 1);
    check(switchView(ram.data(),ram.size(),View::original,probe));
    check(option == 0 && ratio(0x4a814) == 16.f/9);
    check(observe() == View::superwide && option == 1);
    // Start suspends the player alongside opponents and other tasks.
    store(0x42c, 0x0c020ee0u);
    store(0x414, 44u);
    store(0x2a9188, 1u);
    store(0x2a918c, 44u);
    store(0x2a9194, 0x0c2a40e0u);
    store(0x2a91a0, 0x0c03d420u);
    check(observe() == View::superwide && ratio(0x4a814) == 32.f/9);
    auto suspendedPlayer = [&] {
        bool driving = false;
        check(trackScene(ram.data(), ram.size(), &driving));
        return driving;
    };
    for (auto offset : {0x410, 0x414, 0x2a9188, 0x2a918c, 0x2a9194, 0x2a91a0}) {
        std::uint32_t saved;
        std::memcpy(&saved, ram.data() + offset, sizeof(saved));
        store(offset, 0u);
        check(!suspendedPlayer());
        store(offset, saved);
    }
    check(suspendedPlayer());
    check(!canLookAround(ram.data(), ram.size()));
    store(0x2a91a0, 0x0c03d1c0u);
    check(suspendedPlayer());
    store(0x2a91a0, 0x0c03d420u);
    probe = DrivingCamera{};
    probe.restored(ram.data(), ram.size());
    check(observe() == View::superwide); // F12 while paused
    store(0x42c, 0x0c03d420u);
    check(observe() == View::superwide); // resume
    // F12 can jump from a fresh boot to a race or back to the menu.
    probe = DrivingCamera{};
    check(observe() == View::original);
    probe.restored(ram.data(), ram.size());
    check(observe() == View::superwide);
    for (auto offset : {0x46f9c, 0x47084, 0x47140, 0x4a814}) store(offset, 16.f/9);
    probe.restored(ram.data(), ram.size());
    check(observe() == View::superwide && ratio(0x4a814) == 32.f/9);
    store(0x42c, 0x0c03b220u); // finish camera retains the car and three track callbacks
    store(0x2bc1f0, 14u); // GOAL
    check(observe() == View::superwide && option == 1);
    for (auto offset : {0x46f9c, 0x47084, 0x47140, 0x4a814}) check(ratio(offset) == 32.f/9);
    check(!suspendedPlayer() && !canLookAround(ram.data(), ram.size()));
    check(switchView(ram.data(),ram.size(),View::wide,probe));
    store(0x1a3be0, 1.6235412f);
    check(selectTrackAspect(ram.data(), ram.size()));
    check(observe() == View::wide && ratio(0x4a814) == 32.f/9); // wait for projection
    store(0x1a3be0, 3.2470824f);
    check(observe() == View::superwide);
    store(0x42c, 0x0c086240u); // on-track credits
    store(0x2bc1f0, 16u);
    store(0x2bbde4 + 4, 0u); // Arcade fades to black as the track reloads
    check(observe() == View::superwide && option == 1 && ratio(0x4a814) == 32.f/9);
    check(switchView(ram.data(), ram.size(), View::wide, probe));
    check(observe() == View::original && !option); // cannot start from the fade
    store(0x2bbde4 + 4, 0x0c000100u);
    check(observe() == View::superwide && !canLookAround(ram.data(), ram.size()));
    store(0x2bbde4 + 16, 0u); // Single Play GAME OVER has no player task
    store(0x2bc1f0, 17u);
    check(observe() == View::superwide && !canLookAround(ram.data(), ram.size()));
    store(0x2bbde4 + 4, 0u); // scene number alone cannot keep the track camera
    check(observe() == View::original && !option && ratio(0x4a814) == 16.f/9);
    store(0x2bbde4 + 4, 0x0c000100u);
    store(0x2bc1f0, 0u);
    store(0x1a3be0, 1.6235412f);
    check(observe() == View::wide && option == 1);
    for (auto offset : {0x46f9c, 0x47084, 0x47140, 0x4a814}) check(ratio(offset) == 16.f/9);
    check(ratio(0x4a818) == 4.f/3);
    store(0x2bbde4 + 16, 0x0c2fffffu);
    check(!trackScene(ram.data(), ram.size()));
    check(!selectTrackAspect(ram.data(), ram.size()) && option == 0);
    option = 2;
    check(!selectTrackAspect(ram.data(), ram.size()) && option == 2);
    Vertex finish[] = {{80, 300, 5}, {80, 300, 50}};
    check(layoutRace(finish, 2, true) && finish[0].x == 80 && finish[1].x == 140);
    Vertex goal[] = {{80, 300, 5}, {80, 300, 50}, {320, 300, 100}, {560, 300, 50}};
    check(layoutRace(goal, 4, true, true) && goal[0].x == 80 && goal[1].x == 230 &&
          goal[2].x == 320 && goal[3].x == 410);
    Vertex times[] = {
        {144,270,50}, {160,270,50}, {144,246,50}, {160,246,50}, // last split
        {16,188,50}, {72,188,50}, {16,164,50}, {72,164,50},    // TOTAL
        {182,188,50}, {198,188,50}, {182,164,50}, {198,164,50},
        {16,140,50}, {64,140,50}, {16,124,50}, {64,124,50},    // LAP
        {72,156,50}, {88,156,50}, {72,124,50}, {88,124,50},
        {199,304,50}, {327,304,50}, {199,176,50}, {327,176,50}, // placing
        {141,346,50}, {237,346,50}, {141,330,50}, {237,330,50}  // total time
    };
    const auto timeCount = sizeof(times) / sizeof(*times);
    auto wideTimes = std::vector<Vertex>(times, times + timeCount);
    check(layoutRace(wideTimes.data(), wideTimes.size(), true, false));
    check(wideTimes[4].x == 92 && wideTimes[12].x == 92 && wideTimes[9].x == 228.5f);
    auto incomplete = std::vector<Vertex>(times, times + timeCount);
    incomplete[15].x += 1;
    check(layoutRace(incomplete.data(), incomplete.size(), true, true) && incomplete[4].x == 206);
    check(layoutRace(times, timeCount, true, true));
    check(times[4].x == 64 && times[12].x == 64 && times[16].x == 85);
    check(times[1].x == 118 && times[9].x == 132.25f && times[9].y == 188);
    check(times[20].x == 274.625f && times[24].x == 252.875f);

    Vertex v[] = {
        {200,438,50}, {304,438,50}, {200,334,50}, {304,334,50},
        {335,438,50}, {439,438,50}, {335,334,50}, {439,334,50},
        {144,270,50}, {200,142,100}, {480,400,50}, {328,428,9.999999f},
        {400,32,50}, {368,60,2}, {480,225,3.333333f}, {500,350,3.3898306f},
        {500,350,3.38985f}, {420,390,100}, {604,29,50}, {124,65,0.2f}
    };
    check(!layoutRace(v, 0, true) && !layoutRace(v, 20, false));
    std::vector<Vertex> partial(v, v + 20);
    partial[7].y = 340;
    check(layoutRace(partial.data(), partial.size(), true) && partial[8].x == 188);
    check(layoutRace(v, 20, true));
    check(v[0].x == 200 && v[5].x == 439);
    check(v[8].x == 112 && v[9].x == 230 && v[10].x == 473 && v[11].x == 326);
    check(v[12].x == 384 && v[13].x == 360);
    // Depth alone cannot identify the map. Leave these for the draw pass.
    check(v[14].x == 480 && v[14].y == 225 && v[15].x == 500 && v[15].y == 350);
    check(v[16].x == 500 && v[17].x == 420 && v[18].x == 604 && v[19].x == 124);
}
