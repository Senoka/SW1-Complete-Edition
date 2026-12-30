// HORSE CALL (SETTINGS): L3 calls the player's horse. Samurai Warriors Xtreme Legends. After DW4's horse whistle, on this game's own routines.
//
// The game has no use for L3 in a battle. A horse without a rider has a stick of its own (+2D4 across, +2D6 along, as somebody who plays has): the game
// clears it when the rider gets off and goes on reading it, so whoever moves it makes the horse turn, gallop, brake and stand with its own motions. And the
// game notes for each player which horse was ridden last and which came with the saddle (0x51C650): those are not taken away when left behind.
//
// Which horse comes: the one of the saddle; else the one ridden last; else a new one of a slow kind, the player's from then on. It runs from where it
// stands when the way is free and not too long. Otherwise another one comes from where the player does not look, and the first goes when nobody sees it.
// It stops a little beside the player. While L3 stays held the player walks to its side and gets on. Inside castles the game allows no horses.
//
// tools/graphics_code.py, whistle_section: system call 0xA9 before a player's step (14D680), 0xAA before a horse's (169EB0).
#include "ps2/generated.hpp"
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
#include <utility>

namespace ps2::whistle {
namespace {
using u32 = std::uint32_t;

constexpr u32 kGp = 0x00364AF0u, kPeople = kGp - 0x78BCu, kRecords = kGp - 0x7814u, kPlaces = kGp - 0x7818u;
constexpr u32 kMan = 0x2E0u, kMost = 244u;     // bytes of a character; so many there are (more_people.py): from here on a number means nobody
constexpr u32 kRecord = 0x14u;                 // of a horse: +4 the kind, +6 it is there, +7 its number, +A whose (a bit for each entry of kOwned), +E who it came with
constexpr u32 kOwned = 0x0051C650u, kOwn = 0x30u;  // 14 entries: each player's last horse, each one's of the saddle, ... +20 the kind (10 none), +22 the number
constexpr u32 kSaddle = 0x00521288u;           // the kind of the saddle's horse, 6 none; 0x18 to the second player's
constexpr u32 kFlags = 0x00521440u;            // of the battle: 1 it runs, 20 no horses here (castles)
constexpr u32 kPlayer = 0x004F8520u;           // +10 the character, +14 its number; 0x44 to the second player's
constexpr u32 kPad = 0x0036D3B8u, kPadSize = 0x58u, kL3 = 2u;
constexpr u32 kRaw = 0x0036D37Cu, kUp = 0x10u, kRight = 0x20u, kLeft = 0x80u;  // what the controller sent (a bit is 0 while down; kPad has "up" for the stick too)
constexpr u32 kGetsOn = 0x20u;                 // of +2D0: jump, or get on when a horse is near
constexpr u32 kNone = 255u, kStands = 2u, kGallops = 7u, kPlainKind = 1u;

constexpr u32 kMakes = 0x0016D870u, kTakesAway = 0x0016D1C0u, kGroundAt = 0x00161490u, kFree = 0x001606C0u;

constexpr float kRunsFrom = 3000.0f;           // it comes from where it is
constexpr float kBrakes = 440.0f;              // it needs that to stand
constexpr float kBeside = 140.0f;              // it passes beside the player, not into them
constexpr float kReach = 235.0f;               // one can get on from 240
constexpr float kClose = 60.0f, kFar = 280.0f, kNear = 420.0f;  // stops before it is level; comes closer from there; from here they can walk to it
constexpr float kSide = 100.0f, kAhead = -12.0f, kRound = 170.0f, kThere = 16.0f;  // where one gets on; so far out they go round it
constexpr float kSees = 65.0f;                 // degrees to each side of where the camera looks: more than the widest picture has
constexpr float kSeesFar = 3000.0f;            // with two players people are drawn no farther
constexpr float kStep = 150.0f, kStair = 90.0f;
constexpr std::uint64_t kGivesUp = 60 * 25, kStuck = 75, kGone = 45, kAsks = 90;

float ldf(u32 at) { return std::bit_cast<float>(ld32(at)); }
void stf(u32 at, float v) { st32(at, std::bit_cast<u32>(v)); }

// A call into the game's code, on registers of its own
struct Guest {
    static constexpr u32 kBack = 0x0A7FFFE0u;  // no code is there
    Cpu w;
    u32 scratch;
    explicit Guest(const Cpu &c) : w(c), scratch((c.r[29].w[0] & ~15u) - 0x100u) { w.r[29].sd[0] = static_cast<std::int32_t>(scratch - 0x40u); }
    void arg(int i, u32 v) { w.r[4 + i].sd[0] = static_cast<std::int32_t>(v); }
    void argf(int i, float v) { w.f[12 + i] = std::bit_cast<u32>(v); }
    float result() const { return std::bit_cast<float>(w.f[0]); }
    u32 call(u32 routine) {
        w.budget = 0x40000000;
        w.r[31].sd[0] = static_cast<std::int32_t>(kBack);
        w.pc = routine;
        while ((w.pc & ~kUnwind) != kBack && !halted()) {
            w.pc &= ~kUnwind;
            dispatch(w, 0, 0);
        }
        return w.r[2].w[0];
    }
};

enum class Gait { gallop, brake };
struct Spot { float x = 0, z = 0; bool found = false; };
struct Call {
    u32 place = kNone, man = 0;      // the horse on its way, and who called
    Gait gait = Gait::gallop;
    std::uint64_t began = 0, since = 0, better = 0, nearer = 0, gallops = 0, asked = 0;
    int brought = 0;
    float side = 1, x = 0, z = 0, moved = 99, from_x = 0, from_z = 0, left = 0;
    bool held = false, beside = false;
    Spot via;                        // round a corner: first it goes there
};
struct Eye {
    float x = 0, z = 0, to_x = 0, to_z = 1;
    std::uint64_t seen = 0;
};
std::array<Call, 2> g_call;
std::array<Eye, 2> g_eye;
std::array<std::uint64_t, 2> g_plays{};
std::array<u32, 2> g_down{};
std::array<u32, 4> g_leaves{kNone, kNone, kNone, kNone};  // others came for these: they go when nobody sees them
bool g_any = false;

bool log_on() {
    static const bool on = std::getenv("PS2_HORSE_LOG") != nullptr;
    return on;
}
bool busy() { return g_call[0].place != kNone || g_call[1].place != kNone || std::any_of(g_leaves.begin(), g_leaves.end(), [](u32 l) { return l != kNone; }); }
u32 character(u32 number) { return ld32(kPeople) + number * kMan; }
u32 record(u32 place) { return ld32(kRecords) + place * kRecord; }
u32 horse_of(u32 place) { return character(ld8(record(place) + 7u)); }
bool rides(u32 man) { return ld8(man + 0x223u) < kMost; }
bool stopped() { return !(ld32(kFlags) & 1u) || ld32(kFlags) & 0xE2000020u; }
bool waits(u32 place) {  // it is there, a horse, and nobody rides it
    return place < ld32(kPlaces) && ld8(record(place) + 6u) && ld16(record(place) + 4u) < 6u && ld8(horse_of(place) + 0x221u) & 2u && !rides(horse_of(place));
}
u32 owned(u32 whose) {  // the place of that entry's horse
    const u32 number = ld8(kOwned + whose * kOwn + 0x22u);
    for (u32 i = 0; i < ld32(kPlaces) && number < kMost; ++i)
        if (ld8(record(i) + 6u) && ld8(record(i) + 7u) == number) return i;
    return kNone;
}
void disown(u32 place) {
    for (u32 w = 0; w < 4; ++w)
        if (owned(w) == place) st8(kOwned + w * kOwn + 0x22u, static_cast<std::uint8_t>(kMost)), st16(kOwned + w * kOwn + 0x20u, 10);
    st16(record(place) + 0xAu, 0);
}
void belongs(u32 place, u32 whose) {
    if (const u32 before = owned(whose); before != kNone) st16(record(before) + 0xAu, static_cast<std::uint16_t>(ld16(record(before) + 0xAu) & ~(1u << whose)));
    st8(kOwned + whose * kOwn + 0x22u, ld8(record(place) + 7u)), st16(kOwned + whose * kOwn + 0x20u, ld16(record(place) + 4u));
    st16(record(place) + 0xAu, static_cast<std::uint16_t>(ld16(record(place) + 0xAu) | 1u << whose));
}
void stick(u32 man, float x, float z) {
    const float size = std::hypot(x, z), by = size > 0 ? 127.0f / size : 0;
    st16(man + 0x2D4u, static_cast<std::uint16_t>(static_cast<std::int16_t>(x * by)));
    st16(man + 0x2D6u, static_cast<std::uint16_t>(static_cast<std::int16_t>(z * by)));
}
void lets_stand(u32 horse) { stick(horse, 0, 0), st32(horse + 0x2D0u, 0); }

float ground(const Cpu &c, float x, float z) {
    Guest g(c);
    g.argf(0, x), g.argf(1, z), g.arg(0, 0xFFu);
    g.call(kGroundAt);
    return g.result();
}
bool nothing_between(const Cpu &c, float ax, float ay, float az, float bx, float by, float bz) {
    Guest g(c);
    const float v[8] = {ax, ay - 60, az, 1, bx, by - 60, bz, 1};  // heights grow downwards
    for (u32 i = 0; i < 8; ++i) stf(g.scratch + 4 * i, v[i]);
    g.arg(0, g.scratch), g.arg(1, g.scratch + 16u);
    return g.call(kFree) != 0;
}
// Whether a horse gets from the one place to the other in a straight line
bool way_free(const Cpu &c, float px, float pz, float x, float z) {
    const float dx = x - px, dz = z - pz;
    const float first = ground(c, px, pz);
    float level = first;
    const int steps = std::max(1, static_cast<int>(std::ceil(std::hypot(dx, dz) / kStep)));
    for (int i = 1; i <= steps; ++i) {
        const float part = static_cast<float>(i) / static_cast<float>(steps), at = ground(c, px + dx * part, pz + dz * part);
        if (at > 900000.0f || std::fabs(at - level) > kStair) return false;
        level = at;
    }
    return nothing_between(c, px, first, pz, x, level, z);
}
bool way_free(const Cpu &c, u32 man, float x, float z) { return way_free(c, ldf(man), ldf(man + 8u), x, z); }
// On its way from there: is what the camera sees of them on its left or its right?
float side_of(u32 man, u32 horse, u32 player) {
    const Eye &e = g_eye[player];
    return (ldf(man + 8u) - ldf(horse + 8u)) * e.to_x - (ldf(man) - ldf(horse)) * e.to_z >= 0 ? 1.0f : -1.0f;
}
// The side of them it goes past: that one, or the other when something stands in the way there
float free_side(const Cpu &c, u32 man, u32 horse, float side) {
    const float dx = ldf(man) - ldf(horse), dz = ldf(man + 8u) - ldf(horse + 8u), far = std::max(1.0f, std::hypot(dx, dz)), fx = dx / far, fz = dz / far;
    for (const float s : {side, -side})
        if (way_free(c, man, ldf(man) + fz * kBeside * 1.7f * s, ldf(man + 8u) - fx * kBeside * 1.7f * s)) return s;
    return side;
}
bool seen(float x, float z, u32 only = 2) {  // whether one of the players (or only this one) may see something there
    const bool two = g_eye[1].seen + kGone >= frame_count() && g_eye[1].seen <= frame_count();
    for (u32 i = 0; i < 2; ++i) {
        const Eye &e = g_eye[i];
        if (only < 2 && i != only) continue;
        if (e.seen + kGone < frame_count() || e.seen > frame_count()) continue;
        const float dx = x - e.x, dz = z - e.z, far = std::hypot(dx, dz);
        if (far < 250.0f || (far < (two ? kSeesFar : 9000.0f) && dx * e.to_x + dz * e.to_z > far * std::cos(kSees * std::numbers::pi_v<float> / 180.0f))) return true;
    }
    return false;
}
// A place the player does not see, with a free way: beside the camera, so that it does not run through the picture from behind; else behind it
Spot out_of_sight(const Cpu &c, u32 man, u32 player, float nearer, u32 only = 2) {
    const float back = std::atan2(-g_eye[player].to_x, -g_eye[player].to_z);
    for (const float far : {1500.0f, 1200.0f, 900.0f, 650.0f, 400.0f})
        for (const float turn : {70.0f, -70.0f, 58.0f, -58.0f, 45.0f, -45.0f, 25.0f, -25.0f, 0.0f}) {
            const float a = back + turn * std::numbers::pi_v<float> / 180.0f, x = ldf(man) + std::sin(a) * far * nearer, z = ldf(man + 8u) + std::cos(a) * far * nearer;
            if (!seen(x, z, only) && way_free(c, man, x, z)) return {x, z, true};
        }
    // By fences and in narrow places: from round a corner
    for (const float near : {450.0f, 800.0f})
        for (int i = 0; i < 12; ++i) {
            const float a = static_cast<float>(i) * std::numbers::pi_v<float> / 6.0f, wx = ldf(man) + std::sin(a) * near, wz = ldf(man + 8u) + std::cos(a) * near;
            if (!way_free(c, man, wx, wz)) continue;
            for (const float far : {1100.0f, 700.0f})
                for (int j = 0; j < 12; ++j) {
                    const float b = static_cast<float>(j) * std::numbers::pi_v<float> / 6.0f, x = wx + std::sin(b) * far, z = wz + std::cos(b) * far;
                    if (std::hypot(x - ldf(man), z - ldf(man + 8u)) > 600.0f && !seen(x, z, only) && way_free(c, wx, wz, x, z)) return {x, z, true};
                }
        }
    return only < 2 ? Spot{} : out_of_sight(c, man, player, nearer, player);  // the other player looks this way: rather that than no horse
}
// The corner it has to go round to get to them; not found: there is none, or the way is free
Spot corner(const Cpu &c, u32 man, u32 horse) {
    for (const float near : {450.0f, 800.0f, 1200.0f})
        for (int i = 0; i < 12; ++i) {
            const float a = static_cast<float>(i) * std::numbers::pi_v<float> / 6.0f, x = ldf(man) + std::sin(a) * near, z = ldf(man + 8u) + std::cos(a) * near;
            if (way_free(c, man, x, z) && way_free(c, ldf(horse), ldf(horse + 8u), x, z)) return {x, z, true};
        }
    return {};
}
void take_away(const Cpu &c, u32 place) {
    disown(place);
    Guest g(c);
    g.arg(0, ld8(record(place) + 7u)), g.call(kTakesAway);
}
void leaves(const Cpu &c, u32 place) {  // another one comes for it: away with it when nobody sees it, now or later
    const u32 horse = horse_of(place);
    const auto free = std::find(g_leaves.begin(), g_leaves.end(), kNone);
    if (free == g_leaves.end() || !seen(ldf(horse), ldf(horse + 8u))) return take_away(c, place);
    lets_stand(horse);
    disown(place);
    st16(record(place) + 0xAu, 0x8000u);  // (so the game does not take it away while it is seen)
    *free = place;
}
u32 make(const Cpu &c, u32 man, u32 kind, const Spot &s) {
    Guest g(c);
    const float v[8] = {s.x, ground(c, s.x, s.z), s.z, 1, 0, std::atan2(ldf(man) - s.x, ldf(man + 8u) - s.z), 0, 0};  // it looks at them
    for (u32 i = 0; i < 8; ++i) stf(g.scratch + 4 * i, v[i]);
    g.arg(0, kind), g.arg(1, 0xFFu), g.arg(2, g.scratch), g.arg(3, g.scratch + 16u);
    const u32 number = g.call(kMakes);
    for (u32 i = 0; i < ld32(kPlaces); ++i)
        if (ld8(record(i) + 6u) && ld8(record(i) + 7u) == number) {
            st16(record(i) + 0xAu, 0);
            lets_stand(character(number));
            return i;
        }
    return kNone;  // all twenty places are taken
}
float apart(u32 a, u32 b) { return std::hypot(ldf(a) - ldf(b), ldf(a + 8u) - ldf(b + 8u)); }

void comes(const Cpu &c, u32 player, u32 man, u32 place, int brought, bool held) {
    Call &k = g_call[player];
    const u32 horse = horse_of(place);
    k = {};
    k.place = place, k.man = man, k.brought = brought, k.held = held;
    k.began = k.since = k.better = frame_count();
    k.side = free_side(c, man, horse, side_of(man, horse, player));
    k.x = k.from_x = ldf(horse), k.z = k.from_z = ldf(horse + 8u);
    if (apart(man, horse) <= kNear) k.gait = Gait::brake;
    else if (!way_free(c, man, k.x, k.z)) k.via = corner(c, man, horse);
    g_any = true;
}

void calls(const Cpu &c, u32 player, u32 man) {
    const u32 saddle = ld32(kSaddle + 0x18u * player);
    u32 place = owned(player + 2u), kind = saddle < 6u ? saddle : kPlainKind;
    bool own = saddle < 6u || place != kNone;
    if (place != kNone && !waits(place)) place = kNone, own = false;  // somebody else is on it
    if (place == kNone && !own)
        if (const u32 last = owned(player); last != kNone && waits(last)) place = last;
    const char *how = "runs";
    if (place != kNone) {
        const u32 horse = horse_of(place);
        const float far = apart(man, horse);
        if (far > kRunsFrom || (far > kNear && !way_free(c, man, ldf(horse), ldf(horse + 8u)) && !corner(c, man, horse).found)) {
            how = "has no free way";
            if (const Spot s = out_of_sight(c, man, player, 1.0f); s.found) {
                kind = ld16(record(place) + 4u);
                if (const u32 other = make(c, man, kind, s); other != kNone) leaves(c, place), place = other, how = "is brought";
            }
        }
    } else if (const Spot s = out_of_sight(c, man, player, 1.0f); s.found) {
        place = make(c, man, kind, s), how = place == kNone ? "finds no room" : "is new";
    } else {
        how = "finds no place";
    }
    if (*how == 'i') {
        belongs(place, player);
        if (own) belongs(place, player + 2u);
    }
    if (place != kNone) comes(c, player, man, place, 0, true);
    std::fprintf(stderr, "[horse] frame %llu player %u calls: kind %u, place %u, %s from %.0f away%s (saddle %u)\n", static_cast<unsigned long long>(frame_count()), player, place != kNone ? ld16(record(place) + 4u) : kind, place, how,
                 place != kNone ? static_cast<double>(apart(man, horse_of(place))) : 0.0, g_call[player].via.found ? ", round a corner" : "", saddle);
}

void let_go(u32 player, const char *why) {
    Call &k = g_call[player];
    if (k.place == kNone) return;
    if (waits(k.place)) lets_stand(horse_of(k.place));
    std::fprintf(stderr, "[horse] frame %llu player %u: %s after %llu\n", static_cast<unsigned long long>(frame_count()), player, why, static_cast<unsigned long long>(frame_count() - k.began));
    k = {};
    g_any = busy();
}

// The horse has come and L3 is still held: they walk to its side, stop and get on
void gets_on(Call &k, u32 man) {
    if (!waits(k.place) || k.gait != Gait::brake || k.moved > 2.0f) return;
    const u32 horse = horse_of(k.place);
    if (ld16(horse + 0x1B0u) > kStands) return;
    const float hx = ldf(horse), hz = ldf(horse + 8u), dx = ldf(man) - hx, dz = ldf(man + 8u) - hz;
    if (std::hypot(dx, dz) > kNear + 60.0f || std::fabs(ldf(horse + 4u) - ldf(man + 4u)) > 200.0f) return;
    const float turned = ldf(horse + 0x44u), fx = std::sin(turned), fz = std::cos(turned);  // it looks along this; beside it is (fz, -fx)
    const float along = dx * fx + dz * fz, across = dx * fz - dz * fx, side = across < 0 ? -1.0f : 1.0f;
    const std::uint64_t now = frame_count();
    const auto to = [&](float a, float b) { return std::pair<float, float>{hx + fx * a + fz * b * side - ldf(man), hz + fz * a - fx * b * side - ldf(man + 8u)}; };
    std::pair<float, float> way = to(kAhead, kSide);
    const float left = std::hypot(way.first, way.second);
    if (!k.nearer || left < k.left - 5.0f) k.left = left, k.nearer = now;
    if (left <= kThere) k.beside = true;
    else if (left > 60.0f) k.beside = false;
    if (!k.beside && now - k.nearer < 40) {  // else somebody stands there: from where they are, if the game lets them
        if (std::fabs(across) < kSide * 0.7f && std::fabs(along) > 60.0f) way = to(along, kRound);  // round its head or its tail
        stick(man, way.first, way.second);
        return;
    }
    stick(man, 0, 0);
    if (std::hypot(dx, dz) > kReach) {
        if (now - k.nearer > 60) k.nearer = 0;  // once more
        return;
    }
    if (!ld16(man + 0x1B0u)) st32(man + 0x2D0u, ld32(man + 0x2D0u) | kGetsOn);
}

// Up on the D-pad calls and does not walk: what is left is left and right of it
void only_calls(u32 man, u32 player, u32 raw) {
    const u32 sticks = kRaw + kPadSize * player + 4u;  // left x, left y
    const auto pushed = [](u32 v) { return v < 0x50u || v > 0xB0u; };
    if (pushed(ld8(sticks)) || pushed(ld8(sticks + 1u))) return;  // the stick walks
    const float across = raw & kRight ? 1.0f : raw & kLeft ? -1.0f : 0.0f;
    const Eye &e = g_eye[player];
    stick(man, -e.to_z * across, e.to_x * across);  // heights grow downwards, so right of (x, z) is (-z, x)
}

// A character's step begins (a0 its number; the added code asks only for the players)
void player_step(const Cpu &c) {
    const u32 number = c.r[4].w[0], player = ld32(kPlayer + 0x14u) == number ? 0u : ld32(kPlayer + 0x44u + 0x14u) == number ? 1u : 2u;
    if (player > 1) return;
    const u32 man = character(number);
    const std::uint64_t now = frame_count(), before = std::exchange(g_plays[player], now);
    if (!graphics_settings().horse_call) {
        if (g_call[player].place != kNone) let_go(player, "switched off");
        return;
    }
    const bool gone = now < before || now - before > kGone;
    const u32 raw = ~ld32(kRaw + kPadSize * player) & 0xFFFFu, down = graphics_settings().horse_call == 2 ? raw & kUp : ld32(kPad + kPadSize * player) & kL3, was = std::exchange(g_down[player], down);
    if (gone) g_call[player] = {}, g_leaves.fill(kNone), g_any = busy();  // another battle, or a state was loaded
    Call &k = g_call[player];
    if (log_on() && k.place != kNone) {
        const u32 h = horse_of(k.place);
        std::fprintf(stderr, "[horse] %llu man %.0f %.0f %.0f motion %X rides %d L3 %u | horse %.0f %.0f %.0f turned %.2f motion %X gait %d apart %.0f moved %.1f stick %d %d seen %d\n", static_cast<unsigned long long>(now), static_cast<double>(ldf(man)),
                     static_cast<double>(ldf(man + 4u)), static_cast<double>(ldf(man + 8u)), ld16(man + 0x1B0u), rides(man), down, static_cast<double>(ldf(h)), static_cast<double>(ldf(h + 4u)), static_cast<double>(ldf(h + 8u)),
                     static_cast<double>(ldf(h + 0x44u)), ld16(h + 0x1B0u), static_cast<int>(k.gait), static_cast<double>(apart(man, h)), static_cast<double>(k.moved), static_cast<std::int16_t>(ld16(h + 0x2D4u)),
                     static_cast<std::int16_t>(ld16(h + 0x2D6u)), seen(ldf(h), ldf(h + 8u)));
    }
    if (stopped() || ld32(man + 0x268u) & 0x300u) return;
    if (down & kUp && !rides(man)) only_calls(man, player, raw);
    if (k.place != kNone) {
        const u32 horse = horse_of(k.place);
        const bool near = waits(k.place) && apart(man, horse) <= 270.0f, moves = ld16(horse + 0x1B0u) > kStands || k.moved > 2.0f;
        if (near && moves && ld32(man + 0x2D0u) & kGetsOn) k.asked = now, st32(man + 0x2D0u, ld32(man + 0x2D0u) & ~kGetsOn);
        k.held = k.held && down;
        if (ld32(man + 0x2D4u) && !k.held) k.asked = 0;  // they go on
        if (k.held || (k.asked && now - k.asked < kAsks)) gets_on(k, man);
    }
    if (!down || was || gone) return;
    if (rides(man) || (static_cast<std::int16_t>(ld16(man + 0x272u)) + 15) >> 4 <= 0) return;  // they ride, or are beaten
    calls(c, player, man);
}

// a0 the record of a horse that is about to be moved on: it gets its stick here. 1: it is gone
u32 horse_step(const Cpu &c) {
    if (!g_any) return 0;
    const u32 place = (c.r[4].w[0] - ld32(kRecords)) / kRecord;
    for (u32 &l : g_leaves) {
        if (l != place) continue;
        const u32 horse = horse_of(l);
        if (!waits(l)) st16(record(l) + 0xAu, static_cast<std::uint16_t>(ld16(record(l) + 0xAu) & 0x7FFFu)), l = kNone;  // somebody took it
        else if (!seen(ldf(horse), ldf(horse + 8u))) {
            take_away(c, std::exchange(l, kNone));
            g_any = busy();
            return 1;
        }
        g_any = busy();
        return 0;
    }
    for (u32 player = 0; player < 2; ++player) {
        Call &k = g_call[player];
        if (k.place != place) continue;
        const u32 man = k.man, horse = horse_of(place);
        const std::uint64_t now = frame_count();
        if (!waits(place)) { let_go(player, rides(horse) ? "somebody rides it" : "it is gone"); continue; }
        if (now - g_plays[player] > kGone || stopped()) { let_go(player, "nobody plays"); continue; }
        const float dx = ldf(man) - ldf(horse), dz = ldf(man + 8u) - ldf(horse + 8u), far = std::hypot(dx, dz);
        k.moved = std::hypot(ldf(horse) - k.x, ldf(horse + 8u) - k.z), k.x = ldf(horse), k.z = ldf(horse + 8u);
        if (std::hypot(k.x - k.from_x, k.z - k.from_z) > 120.0f) k.from_x = k.x, k.from_z = k.z, k.better = now;
        const auto change = [&](Gait g) { k.gait = g, k.since = now, k.better = now, k.from_x = k.x, k.from_z = k.z; };
        // where it goes: straight past them, not into them
        const float aside = far > kBeside ? kBeside / far : 1.0f, ahead = std::sqrt(1 - aside * aside), rest = far * ahead;
        const float ax = dx * ahead + dz * aside * k.side, az = dz * ahead - dx * aside * k.side;
        const u32 motion = ld16(horse + 0x1B0u);
        if (k.via.found && k.gait == Gait::gallop && now - k.better <= kStuck && now - k.began <= kGivesUp) {
            const float vx = k.via.x - k.x, vz = k.via.z - k.z;
            if (std::hypot(vx, vz) > 160.0f && !(now % 15 == 0 && way_free(c, man, k.x, k.z))) {
                stick(horse, vx, vz);
                continue;
            }
            k.via = {}, k.gallops = now, k.side = free_side(c, man, horse, side_of(man, horse, player));
        }
        if (k.gait == Gait::gallop) {
            const bool full = motion == kGallops;
            if (!full) k.gallops = now;
            // Setting off (it stops at once then) goes over into the full gallop, which takes kBrakes to stop: not that near, or it runs far past them
            const float length = static_cast<float>(static_cast<std::int32_t>(ld32(ld32(horse + 0x1C8u) + 4u)));
            const bool full_next = !full && motion > kStands && ldf(horse + 0x1B4u) + 2.5f * ldf(horse + 0x1BCu) >= length;
            if (full ? rest < kBrakes && now - k.gallops > 8 : rest < kClose || (full_next && rest < kBrakes)) change(Gait::brake);
        } else if ((motion <= kStands || now - k.since > 100) && now - k.since > 8) {
            if (far > (k.held ? kNear + 60.0f : kFar)) change(Gait::gallop), k.side = free_side(c, man, horse, side_of(man, horse, player));
            else if (!k.held && (!k.asked || now - k.asked > kAsks)) { let_go(player, "it is there"); continue; }
        }
        if (now - k.began > kGivesUp) { let_go(player, "it gives up"); continue; }
        if (k.gait != Gait::brake && now - k.better > kStuck) {  // it does not get on: once more from another side, or it is near enough
            if (far < kNear && k.held) { change(Gait::brake); continue; }
            const Spot s = far > kNear && k.brought < 2 ? out_of_sight(c, man, player, k.brought ? 0.6f : 0.8f) : Spot{};
            const u32 other = s.found ? make(c, man, ld16(record(place) + 4u), s) : kNone;
            if (other == kNone) { let_go(player, far < kNear ? "it is there" : "something is in its way"); continue; }
            const u32 whose = ld16(record(place) + 0xAu);
            const int brought = k.brought + 1;
            const bool held = k.held;
            leaves(c, place);
            for (u32 w = 0; w < 4; ++w)
                if (whose >> w & 1u) belongs(other, w);
            comes(c, player, man, other, brought, held);
            return ld8(record(place) + 6u) ? 0 : 1;
        }
        if (k.gait == Gait::brake) lets_stand(horse);
        else stick(horse, ax, az);
    }
    return 0;
}
}  // namespace

// Where a player's camera is and looks (camera.cpp)
void eye(u32 player, u32 camera) {
    if (player > 1) return;
    const float dx = ldf(camera + 0x10u) - ldf(camera), dz = ldf(camera + 0x18u) - ldf(camera + 8u), far = std::hypot(dx, dz);
    if (far > 1.0f) g_eye[player] = {ldf(camera), ldf(camera + 8u), dx / far, dz / far, frame_count()};
}

// System calls 0xA9 (a character's number) and 0xAA (a horse's record)
u32 call(Cpu &c, u32 kind) {
    if (kind) return horse_step(c);
    player_step(c);
    return 0;
}

}  // namespace ps2::whistle
