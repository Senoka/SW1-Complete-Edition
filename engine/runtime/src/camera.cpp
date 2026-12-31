// The camera behind the player: FIELD OF VIEW and CAMERA HEIGHT (GRAPHICS), CENTER CAMERA and RIGHT STICK (SETTINGS). Samurai Warriors Xtreme Legends.
//
// 163990 moves that camera, for each player once a step of the game, and hands it to the picture with 1681D0. There our code
// (tools/graphics_code.py, camera_section) makes system calls 0xA4 to 0xA6. Field of view and height are done to the picture only: the
// game's camera gets the higher place and the wider angle right before it is handed over, and its own numbers again behind that. So the
// game goes on moving the camera it knows, by its own rules. The game's own test for walls (160720) decides how high it may go.
//
// While the player aims a bow the camera is their eye, 20 from the point it looks at (behind them: about 750). The ring to aim with and the arrow go by the
// game's camera, so all but FIELD OF VIEW stays out of it then.
//
// The camera's record: +00 its place, +10 what it looks at, +20 pitch, +24 heading, +30 the angle from top to bottom, +3C the view. Heights
// grow downwards. The angle of the camera behind the player is 30 degrees.
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <numbers>

namespace ps2::whistle { void eye(std::uint32_t player, std::uint32_t camera); }  // whistle.cpp
namespace ps2::camera {
namespace {
using u32 = std::uint32_t;

constexpr u32 kWords = 0x06005800u, kSpecial = kWords + 0x38u, kFrom = kWords + 0x40u, kAt = kWords + 0x50u;  // graphics_code.py: SETTINGS
constexpr u32 kPlayers = 0x0051C480u, kPlayer = 0x30u, kPad = 0x0036D3B8u, kPadSize = 0x58u, kL1 = 0x400u;
constexpr u32 kSticks = 0x0036D37Eu;  // of the first controller, as it sent them: right x, right y, left x, left y
constexpr u32 kTurned = 0x44u;  // of a character: the way it faces
constexpr u32 kTurns[7] = {0, 1, 2, 4, 5, 6, 9};  // words of the camera: its place, what it looks at, its heading
constexpr float kTiltLeast = -12.0f, kTiltMost = 42.0f;  // degrees, RIGHT STICK
constexpr float kEye = 40.0f;  // nearer to what it looks at: the player's eye, aiming
constexpr float kPi = std::numbers::pi_v<float>, kDegree = kPi / 180.0f, kSteepest = 72.0f * kDegree, kFlattest = 2.0f * kDegree;

float ldf(u32 at) { return std::bit_cast<float>(ld32(at)); }
void stf(u32 at, float v) { st32(at, std::bit_cast<u32>(v)); }
float turned(float a) { return std::remainder(a, 2.0f * kPi); }

struct View {
    std::uint64_t seen = 0;
    std::array<float, 3> last{};
    float by = 0, wider = 0;  // degrees, now
    float to = 0, most = 0;   // how high it goes in this step, as far as it is known
    int tries = 0, nearer = 0, swing = 0;
    float across = 0, tilt = 0;  // RIGHT STICK: degrees around in this step (to the right), and up so far
    float height = 0;            // the part of `most` that is CAMERA HEIGHT
    std::uint64_t moved = 0;     // when the stick last moved it
    std::array<u32, 7> came{}, went{};  // the game's camera before this step's turn, and after it
    float goal = 0;           // where the swing ends
    u32 held = 0;
    bool cut = true, changed = false;
    std::array<u32, 7> kept{};
};
std::array<View, 2> g_views;
View *g_now = nullptr;
u32 g_cam = 0;

struct Higher {
    std::array<float, 3> place, at;
};
// The camera `by` degrees higher around what it looks at. For CAMERA HEIGHT (`own` of them) it is a little farther away the higher it is, and
// does not look down by all of that: the player stands a little lower in the picture, with more to see ahead of them.
Higher higher(u32 cam, float by, float own, float angle) {
    std::array<float, 3> e, t;
    for (u32 i = 0; i < 3; ++i) e[i] = ldf(cam + 4 * i), t[i] = ldf(cam + 0x10u + 4 * i);
    const float dx = t[0] - e[0], dz = t[2] - e[2], ahead = std::hypot(dx, dz), below = t[1] - e[1];
    if (ahead < 1.0f) return {e, t};
    const float from = std::atan2(below, ahead), to = by < 0 ? std::min(from, std::max(from + by * kDegree, kFlattest)) : std::max(from, std::min(from + by * kDegree, kSteepest));
    const float up = std::clamp(to - from, 0.0f, std::max(own, 0.0f) * kDegree), far = std::hypot(ahead, below) * (1.0f + 0.8f * up / (45.0f * kDegree));
    const float less = std::min(0.25f * up, 0.15f * angle), x = dx / ahead, z = dz / ahead;
    Higher h;
    h.place = {t[0] - x * far * std::cos(to), t[1] - far * std::sin(to), t[2] - z * far * std::cos(to)};
    h.at = {h.place[0] + x * far * std::cos(to - less), h.place[1] + far * std::sin(to - less), h.place[2] + z * far * std::cos(to - less)};
    return h;
}

// The game's camera goes around what it looks at by this angle
void around(float step) {
    const float dx = ldf(g_cam + 0x10u) - ldf(g_cam), dz = ldf(g_cam + 0x18u) - ldf(g_cam + 8u), far = std::hypot(dx, dz), now = std::atan2(dx, dz) + step;
    stf(g_cam, ldf(g_cam + 0x10u) - far * std::sin(now));
    stf(g_cam + 8u, ldf(g_cam + 0x18u) - far * std::cos(now));
    stf(g_cam + 0x24u, turned(ldf(g_cam + 0x24u) + step));
}

// CENTER CAMERA: a press of L1 swings the camera behind the player, over some steps, whatever they are doing. (The game does it by itself only
// while they stand and guard.) It ends where they faced at the press: following them would go round and round with the stick held to a side.
void center(View &v, u32 player, u32 man, bool on) {
    const u32 held = ld32(kPad + kPadSize * player) & 0xFFFFu, pressed = held & ~v.held;
    v.held = held;
    if (pressed & kL1) v.tilt = 0;  // (RIGHT STICK: level again)
    if (!on) v.swing = 0;
    else if (pressed & kL1) v.swing = 60, v.goal = ldf(man + kTurned);
    if (!v.swing) return;
    --v.swing;
    const float dx = ldf(g_cam + 0x10u) - ldf(g_cam), dz = ldf(g_cam + 0x18u) - ldf(g_cam + 8u), far = std::hypot(dx, dz);
    if (far < 1.0f) return;
    const float heading = std::atan2(dx, dz), miss = turned(v.goal - heading), size = std::fabs(miss);
    if (size < 0.01f) {
        v.swing = 0;
        return;
    }
    around(std::copysign(std::min(size, std::max(0.2f * size, 0.04f)), miss));
}

// RIGHT STICK (the game itself has no use for it): across takes the camera around the player, up looks up and down looks down (INVERT CAMERA: the other way round), on top of CAMERA HEIGHT. The game's
// camera goes on from where it was taken: it keeps its distance, stays there while the player stands, and swings behind them again as they run.
void stick(View &v, u32 player, int speed, bool invert, bool special) {
    v.across = 0;
    if (!speed) v.tilt = 0;
    if (!speed || special) return;
    float s[2];
    for (u32 i = 0; i < 2; ++i) {
        const float raw = (static_cast<float>(ld8(kSticks + kPadSize * player + i)) - 127.5f) / 127.5f, size = std::clamp((std::fabs(raw) - 0.25f) / 0.7f, 0.0f, 1.0f);
        s[i] = std::copysign(size * size * 0.6f + size * 0.4f, raw);
    }
    if (s[0] == 0 && s[1] == 0) return;
    const float fast = speed == 1 ? 0.55f : speed == 2 ? 1.0f : 1.6f;
    v.swing = 0, v.moved = frame_count();
    v.across = 2.6f * fast * s[0];
    v.tilt = std::clamp(v.tilt + (invert ? -1.1f : 1.1f) * fast * s[1], kTiltLeast, kTiltMost);
    if (v.across != 0) around(v.across * kDegree);
}

// The place to be tested for a wall between it and the player goes to kFrom and kAt. 0: nothing to test
u32 test(View &v) {
    if (v.to == 0.0f && v.across == 0.0f) return 0;
    const Higher h = higher(g_cam, v.to, v.height, ldf(g_cam + 0x30u));
    for (u32 i = 0; i < 3; ++i) stf(kFrom + 4 * i, h.place[i]), st32(kAt + 4 * i, ld32(g_cam + 0x10u + 4 * i));
    stf(kFrom + 12u, 1.0f), stf(kAt + 12u, 1.0f);
    return 1;
}

u32 settle(View &v) {
    const float wider = ld32(kSpecial) ? 0.0f : static_cast<float>(graphics_settings().field_of_view - 30);
    if (v.cut) {
        v.by = v.to, v.wider = wider;
    } else {
        const bool stick = v.moved + 30 > frame_count() && v.moved <= frame_count();
        v.by += (v.to - v.by) * (stick ? 0.3f : v.to < v.by ? 0.2f : 0.08f);  // out of a wall's way sooner than back
        v.wider += (wider - v.wider) * 0.12f;
        if (std::fabs(v.to - v.by) < 0.05f) v.by = v.to;
        if (std::fabs(wider - v.wider) < 0.05f) v.wider = wider;
    }
    v.changed = v.by != 0.0f || v.wider != 0.0f;
    if (!v.changed) return 0;
    for (u32 i = 0; i < 3; ++i) v.kept[i] = ld32(g_cam + 4 * i), v.kept[3 + i] = ld32(g_cam + 0x10u + 4 * i);
    v.kept[6] = ld32(g_cam + 0x30u);
    const float angle = ldf(g_cam + 0x30u) + v.wider * kDegree;
    if (v.by != 0.0f) {
        const Higher h = higher(g_cam, v.by, v.height, angle);
        for (u32 i = 0; i < 3; ++i) stf(g_cam + 4 * i, h.place[i]), stf(g_cam + 0x10u + 4 * i, h.at[i]);
    }
    stf(g_cam + 0x30u, angle);
    return 0;
}

u32 begin(u32 cam, u32 player, u32 man) {
    g_cam = cam, g_now = nullptr;
    const u32 index = (player - kPlayers) / kPlayer;
    if (index > 1) return 0;
    View &v = g_views[index];
    g_now = &v;
    const GraphicsSettings s = graphics_settings();
    const bool special = ld32(kSpecial) != 0;  // an attack or the like has a camera of its own now
    const float ex = ldf(cam + 0x10u) - ldf(cam), ey = ldf(cam + 0x14u) - ldf(cam + 4u), ez = ldf(cam + 0x18u) - ldf(cam + 8u);
    const bool own = special || std::hypot(ex, ey, ez) < kEye;
    center(v, index, man, s.center_camera && !own);
    for (u32 i = 0; i < 7; ++i) v.came[i] = ld32(cam + 4 * kTurns[i]);
    stick(v, index, s.right_stick, s.invert_camera != 0, own);
    for (u32 i = 0; i < 7; ++i) v.went[i] = ld32(cam + 4 * kTurns[i]);
    whistle::eye(index, cam);
    const std::uint64_t frame = frame_count();
    const std::array<float, 3> now{ldf(cam), ldf(cam + 4u), ldf(cam + 8u)};
    v.cut = v.seen + 8 < frame || v.seen > frame || std::hypot(now[0] - v.last[0], now[1] - v.last[1], now[2] - v.last[2]) > 200.0f;
    v.seen = frame, v.last = now;
    // A picture that shows less from top to bottom goes up less, or the enemies ahead would leave it at the top
    v.height = own ? 0.0f : static_cast<float>(s.camera_height) * (0.1f + 0.9f * static_cast<float>(s.field_of_view) / 60.0f);
    v.most = v.to = own ? 0.0f : std::clamp(v.height + v.tilt, kTiltLeast, std::max(v.height, kTiltMost));
    v.tries = v.nearer = 0;
    return test(v) ? 1 : settle(v);
}

u32 tested(bool wall) {
    View &v = *g_now;
    if (wall) {
        if (v.across != 0.0f) {  // the stick takes it around a room: closer to the player where the walls are close, or not at all. The game takes it back out by itself
            const bool room = ++v.nearer < 12;
            const float part = 1.0f - 0.055f * static_cast<float>(v.nearer);
            for (u32 i = 0; i < 7; ++i) st32(g_cam + 4 * kTurns[i], room ? v.went[i] : v.came[i]);
            for (u32 i = 0; i < 3 && room; ++i) stf(g_cam + 4 * i, std::lerp(ldf(g_cam + 0x10u + 4 * i), std::bit_cast<float>(v.went[i]), part));
            if (!room) v.across = 0.0f;
        } else {
            v.to = ++v.tries < 5 ? v.to - v.most / 5.0f : 0.0f;
        }
        if (test(v)) return 1;
    }
    return settle(v);
}

void done() {
    static const bool log = std::getenv("PS2_CAMERA_LOG") != nullptr;
    if (!g_now) return;
    if (log) {
        const u32 man = ld32(kPlayers + kPlayer * static_cast<u32>(g_now - g_views.data()) + 0x18u);
        const float dx = ldf(g_cam + 0x10u) - ldf(g_cam), dy = ldf(g_cam + 0x14u) - ldf(g_cam + 4u), dz = ldf(g_cam + 0x18u) - ldf(g_cam + 8u);
        std::fprintf(stderr, "[camera] frame %llu view %d special %u heading %.1f down %.1f far %.0f angle %.1f up %.1f of %.0f | faces %.1f move %02X stick %.1f enemy %.0f at %.1f turns to %.1f | sticks %08X %08X %08X tilt %.1f\n",
                     static_cast<unsigned long long>(frame_count()), static_cast<int>(g_now - g_views.data()), ld32(kSpecial), std::atan2(dx, dz) / kDegree, std::atan2(dy, std::hypot(dx, dz)) / kDegree,
                     std::hypot(dx, dy, dz), ldf(g_cam + 0x30u) / kDegree, g_now->by, g_now->to, ldf(man + kTurned) / kDegree, ld32(man + 0x1B0u) & 0xFFFFu, ldf(man + 0x2D8u) / kDegree, ldf(man + 0x228u),
                     ldf(man + 0x22Cu) / kDegree, ldf(man + 0x204u) / kDegree,
                     ld32(0x0036D378u), ld32(0x0036D37Cu), ld32(0x0036D380u), g_now->tilt);
    }
    static const bool where = std::getenv("PS2_WHERE_LOG") != nullptr;  // where the first two characters are (a duel: the player and the computer)
    if (where && g_now == g_views.data()) {
        const u32 one = ld32(0x00364AF0u - 0x78BCu), two = one + 0x2E0u;
        std::fprintf(stderr, "[where] %llu %.0f %.0f %.0f %.0f stick %.2f move %X\n", static_cast<unsigned long long>(frame_count()), ldf(one), ldf(one + 8u), ldf(two), ldf(two + 8u), ldf(two + 0x2D8u), ld32(two + 0x1B0u) & 0xFFFFu);
    }
    if (g_now->changed) {
        for (u32 i = 0; i < 3; ++i) st32(g_cam + 4 * i, g_now->kept[i]), st32(g_cam + 0x10u + 4 * i, g_now->kept[3 + i]);
        st32(g_cam + 0x30u, g_now->kept[6]);
    }
    g_now = nullptr;
}
}  // namespace

// System calls 0xA4 (the camera, the player's record, the character), 0xA5 (what the test for walls found) and 0xA6. 1: test the place at kFrom
u32 call(u32 kind, u32 a, u32 b, u32 c) {
    if (kind == 0) return begin(a, b, c);
    if (kind == 1) return g_now ? tested(a != 0) : 0;
    done();
    return 0;
}

}  // namespace ps2::camera
