// People completely behind walls are not drawn.
//
// In a castle everybody is close by, so the game draws all of them in full, through three walls: a hundred thousand triangles a frame for an
// empty room (the console never had more than some thirty people to draw). The game draws the scenery first. The graphics card then makes a
// small map of how near it is (fx.wgsl, walls), which comes back a picture or two later (hidden.inl). Before the people of a picture are drawn
// (effects.cpp, mark), whoever is behind that with all of a generous box is marked in a table that the game's drawing loop looks at
// (tools/graphics_code.py, hidden_section): it then takes the way the game has for people it does not want to show.
//
// A person is left out only when hidden several times in a row, and comes back at once. Where there is any doubt they are drawn.
#include "ps2/hidden.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <utility>

namespace ps2::hidden {
namespace {

using u32 = std::uint32_t;

constexpr u32 kTable = 0x06006800u, kPeople = 244;                                  // a byte each: 4 = not drawn (graphics_code.py)
constexpr u32 kGp = 0x00364AF0u, kSlotSize = 0x3A0u, kPersonSize = 0x2E0u;
constexpr int kPatience = 3;
constexpr u32 kOldest = 6;  // pictures: an older map says nothing any more

std::mutex g_lock;
Scene g_ready;          // the last one that came back
bool g_fresh = false;

Scene g_scene;          // the emulation thread's own from here on
struct View {
    u32 serial = 0;
    float matrix[16] = {};
};
std::array<View, 16> g_views;  // the cameras of the last pictures
u32 g_serial = 0;
std::array<int, kPeople> g_times;
bool g_marked = false;

float real(u32 at) {
    const u32 v = ld32(at);
    float f;
    __builtin_memcpy(&f, &v, 4);
    return f;
}

// Whether all of a box round the person was behind the scenery for the camera `m`.
bool behind(const float *m, float px, float py, float pz) {
    float left = 1e9f, right = -1e9f, up = 1e9f, down = -1e9f, nearest = 0;
    for (int i = 0; i < 8; ++i) {  // up is the smaller y; the place is that of the hips
        const float x = px + (i & 1 ? 130.0f : -130.0f), y = py + (i & 2 ? 100.0f : -170.0f), z = pz + (i & 4 ? 130.0f : -130.0f);
        const float w = x * m[3] + y * m[7] + z * m[11] + m[15];
        if (!(w > 60.0f)) return false;  // at the camera, or behind it (the game leaves those out itself)
        const float k = 1.0f / w;
        const float sx = ((x * m[0] + y * m[4] + z * m[8] + m[12]) * k - g_scene.left) * 0.5f, sy = ((x * m[1] + y * m[5] + z * m[9] + m[13]) * k - g_scene.top) * 0.5f;
        left = std::min(left, sx), right = std::max(right, sx), up = std::min(up, sy), down = std::max(down, sy);
        nearest = std::max(nearest, (x * m[2] + y * m[6] + z * m[10] + m[14]) * k);
    }
    if (!(right - left < 4.0f * kWide) || !(down - up < 8.0f * kHigh)) return false;
    // Two samples more all round, for what has moved since; and who reaches out of the picture may come in.
    const int x0 = static_cast<int>(std::floor(left)) - 2, x1 = static_cast<int>(std::ceil(right)) + 2;
    const int y0 = std::max(static_cast<int>(std::floor(up)) - 2, 0), y1 = std::min(static_cast<int>(std::ceil(down)) + 2, kHigh - 1);
    if (x0 < 0 || x1 >= kWide || y0 > y1) return false;
    nearest += 2.0f;
    for (int y = y0; y <= y1; ++y) {
        const float *row = g_scene.depth.data() + y * kWide;
        for (int x = x0; x <= x1; ++x)
            if (row[x] < nearest) return false;
    }
    return true;
}

void clear() {
    if (!g_marked) return;
    for (u32 i = 0; i < kPeople; ++i) st8(kTable + i, 0);
    g_times.fill(0);
    g_marked = false;
}

}  // namespace

void hand_over(Scene &scene) {
    const std::lock_guard<std::mutex> hold(g_lock);
    std::swap(g_ready, scene);
    g_fresh = true;
}

u32 before_people(bool indoors, bool one_view, u32 camera) {
    static const int mode = [] { const char *v = std::getenv("PS2_HIDDEN"); return v ? std::atoi(v) : 1; }();  // PS2_HIDDEN=0: everybody is drawn; 2: a line now and then
    if (!indoors || !one_view || !mode) {
        clear();
        return 0;
    }
    if (!++g_serial) ++g_serial;
    View &here = g_views[g_serial % g_views.size()];
    here.serial = g_serial;
    for (u32 i = 0; i < 16; ++i) here.matrix[i] = real(camera + 4 * i);
    {
        const std::lock_guard<std::mutex> hold(g_lock);
        if (g_fresh) std::swap(g_scene, g_ready);
        else if (g_scene.serial && g_serial - g_scene.serial <= kOldest) return g_serial;  // nothing new: what was found last still stands
        g_fresh = false;
    }
    const View &then = g_views[g_scene.serial % g_views.size()];
    const u32 slots = ld32(kGp - 0x7740u), people = ld32(kGp - 0x78BCu);
    if (!g_scene.serial || then.serial != g_scene.serial || g_serial - g_scene.serial > kOldest || slots < 0x00100000u || people < 0x00100000u) {
        clear();
        return g_serial;
    }
    int hid = 0, all = 0;
    std::array<bool, kPeople> now{};
    for (u32 n = 0; n < kPeople; ++n) {
        const u32 slot = slots + n * kSlotSize, word = ld32(slot + 0x398u);
        if ((word >> 16 & 0xFFu) != 1u) continue;
        const u32 who = word & 0xFFFFu;
        if (who < 4 || who >= kPeople) continue;  // the players and those close to them
        ++all;
        const u32 at = people + who * kPersonSize;
        const float x = real(at), y = real(at + 4), z = real(at + 8);
        now[who] = std::isfinite(x) && std::isfinite(y) && std::isfinite(z) && behind(then.matrix, x, y, z);
    }
    for (u32 who = 0; who < kPeople; ++who) {
        g_times[who] = now[who] ? std::min(g_times[who] + 1, kPatience) : 0;
        const std::uint8_t mark = g_times[who] >= kPatience ? 4 : 0;
        if (mark) ++hid;
        if (ld8(kTable + who) != mark) st8(kTable + who, mark);
    }
    g_marked = true;
    static u32 said = 0;
    if (mode == 2 && said++ % 60 == 0)
        std::fprintf(stderr, "[hidden] frame %llu: %d of %d people hidden, by the picture %u before\n", static_cast<unsigned long long>(frame_count()), hid, all, g_serial - g_scene.serial);
    return g_serial;
}

}  // namespace ps2::hidden
