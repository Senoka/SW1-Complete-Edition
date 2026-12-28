// The work the game does for every person, every frame, with the PC's own vector arithmetic: keeping people apart (every pair of them is
// looked at) and building their skeletons. The translation asks here first (recomp/natives.hpp); what comes out is bit for bit what the
// game's own code makes, and the same number of cycles is counted, so nothing in a fight changes. Whatever is out of the ordinary (a number
// at the very top of the range, a pair that is close, an odd address, the end of a time slice) is left to the game's own code.
// PS2_PEOPLE=0: all of it off. PS2_PEOPLE_CHECK=1: every result is worked out a second time with the old arithmetic and compared.
#include "ps2/generated.hpp"
#include "ps2/vu_ops.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ps2::people {
namespace {

#define PEOPLE_FAR __attribute__((noinline))
#define PEOPLE_HERE __attribute__((always_inline))
#define PEOPLE_IN inline PEOPLE_HERE

const bool g_on = [] { const char *v = std::getenv("PS2_PEOPLE"); return !v || v[0] != '0'; }();
const bool g_check = std::getenv("PS2_PEOPLE_CHECK") != nullptr;

struct Count {
    const char *name;
    std::uint64_t taken{}, left{}, checked{}, wrong{};
    void say() const {
        std::fprintf(stderr, "[people] %s: %llu done here, %llu left to the game, %llu compared, %llu wrong\n", name, static_cast<unsigned long long>(taken),
                     static_cast<unsigned long long>(left), static_cast<unsigned long long>(checked), static_cast<unsigned long long>(wrong));
    }
};
Count g_pairs{"pairs of people"}, g_turned{"bones turned"}, g_placed{"bones placed"};

// Plain memory of the game (no registers, nothing that is watched) or null.
std::uint8_t *room(std::uint32_t a, std::uint32_t bytes) {
    if (a <= g_store_ram_end && bytes <= g_store_ram_end - a) return g_ram + a;
    if (a >= kScratchpadBase && bytes <= kScratchpadSize && a - kScratchpadBase <= kScratchpadSize - bytes) return g_spr + (a - kScratchpadBase);
    return nullptr;
}
template <typename T> PEOPLE_IN T at(const std::uint8_t *p, std::uint32_t offset) {
    T v;
    std::memcpy(&v, p + offset, sizeof v);
    return v;
}

// ---- eight lanes: two vectors of the PS2 side by side. Under MXCSR = kCutCsr, as vu::v4::*_cut.
using ps2::u32x4;
using u32x8 = std::uint32_t __attribute__((vector_size(32)));
using s32x8 = std::int32_t __attribute__((vector_size(32)));
using f32x8 = float __attribute__((vector_size(32)));

PEOPLE_IN u32x8 both(u32x4 a, u32x4 b) { return __builtin_shufflevector(a, b, 0, 1, 2, 3, 4, 5, 6, 7); }
PEOPLE_IN u32x4 low(u32x8 a) { return __builtin_shufflevector(a, a, 0, 1, 2, 3); }
PEOPLE_IN u32x4 high(u32x8 a) { return __builtin_shufflevector(a, a, 4, 5, 6, 7); }
PEOPLE_IN u32x8 all(std::uint32_t x) { return u32x8{x, x, x, x, x, x, x, x}; }
PEOPLE_IN u32x8 pick(u32x8 mask, u32x8 yes, u32x8 no) { return (yes & mask) | (no & ~mask); }
PEOPLE_IN u32x4 get(const void *p) { u32x4 v; std::memcpy(&v, p, 16); return v; }
PEOPLE_IN u32x8 get8(const void *p) { u32x8 v; std::memcpy(&v, p, 32); return v; }
PEOPLE_IN void put(void *p, u32x4 v) { std::memcpy(p, &v, 16); }
PEOPLE_IN void put8(void *p, u32x8 v) { std::memcpy(p, &v, 32); }
PEOPLE_IN bool any(u32x8 m) {
#if defined(__AVX2__)
    return __builtin_ia32_movmskps256((f32x8)m) != 0;
#else
    return (vu::v4::tops(low(m)) | vu::v4::tops(high(m))) != 0;
#endif
}

#if defined(__AVX2__)
PEOPLE_IN u32x8 mul(u32x8 a, u32x8 b, u32x8 &bad) {
    const u32x8 r = (u32x8)((f32x8)a * (f32x8)b);
    bad |= (u32x8)((s32x8)(r & 0x7FFFFFFFu) > 0x7F7FFFFE);
    return r;
}
PEOPLE_IN u32x8 add(u32x8 a, u32x8 b, u32x8 &bad) {
    const u32x8 swap = (u32x8)((s32x8)(b & 0x7F800000u) > (s32x8)(a & 0x7F800000u));
    const u32x8 x = (a ^ b) & swap, big = a ^ x;
    u32x8 small = b ^ x;
    const u32x8 diff = ((big >> 23) & 0xFFu) - ((small >> 23) & 0xFFu);
    small &= (u32x8)((s32x8)__builtin_ia32_psllv8si((s32x8)all(~0u), (s32x8)diff) >> 1) & (u32x8)((s32x8)diff < 25);
    const u32x8 r = (u32x8)((f32x8)big + (f32x8)small);
    bad |= (u32x8)((s32x8)(r & 0x7FFFFFFFu) > 0x7F7FFFFE);
    return r;
}
#else
PEOPLE_IN u32x8 mul(u32x8 a, u32x8 b, u32x8 &bad) {
    u32x4 b0{}, b1{};
    const u32x4 r0 = vu::v4::mul_cut(low(a), low(b), b0), r1 = vu::v4::mul_cut(high(a), high(b), b1);
    bad |= both(b0, b1);
    return both(r0, r1);
}
PEOPLE_IN u32x8 add(u32x8 a, u32x8 b, u32x8 &bad) {
    u32x4 b0{}, b1{};
    const u32x4 r0 = vu::v4::add_cut(low(a), low(b), b0), r1 = vu::v4::add_cut(high(a), high(b), b1);
    bad |= both(b0, b1);
    return both(r0, r1);
}
#endif
PEOPLE_IN u32x8 madd(u32x8 acc, u32x8 a, u32x8 b, u32x8 &bad) { return add(acc, mul(a, b, bad), bad); }

// One lane of each half over the whole half; and any four lanes of two vectors, the same ones in both halves (8 and up: of the second).
#define PEOPLE_SPREAD(v, k) __builtin_shufflevector(v, v, k, k, k, k, 4 + (k), 4 + (k), 4 + (k), 4 + (k))
#define PEOPLE_LANES(a, b, i, j, l, m) __builtin_shufflevector(a, b, i, j, l, m, (i) + 4, (j) + 4, (l) + 4, (m) + 4)

// The size of a number as the vector unit's CLIP sees it: a denormal is nothing.
PEOPLE_IN u32x8 size_of(u32x8 v) { return v & 0x7FFFFFFFu & (u32x8)((v & 0x7F800000u) != 0u); }

bool same(const char *what, Count &count, const void *mine, const void *theirs, std::size_t bytes) {
    if (++count.checked % 200000u == 0) count.say();
    if (!std::memcmp(mine, theirs, bytes)) return true;
    if (++count.wrong <= 8) {
        std::fprintf(stderr, "[people] %s differs (here/there):", what);
        const auto *a = static_cast<const std::uint8_t *>(mine), *b = static_cast<const std::uint8_t *>(theirs);
        for (std::uint32_t k = 0; k < bytes / 4; ++k) std::fprintf(stderr, "%s%08X/%08X", k % 4 ? " " : "\n   ", at<std::uint32_t>(a, 4 * k), at<std::uint32_t>(b, 4 * k));
        std::fprintf(stderr, "\n");
    }
    return false;
}

// ---- 0023CFB0: three angles and a place become the four rows of a bone (the vector program at 0x50 of unit 0)

struct Turner {
    u32x8 round, half, quarter;     // the limits of the three CLIPs
    u32x8 whole, turned;            // a whole turn, half a turn
    u32x8 minus, plus;              // half a turn, for the one side and for the other
    u32x8 one, sine[4], cosine[2][4], sign[2];
};

// Sine and cosine of eight angles, every step as in the program.
PEOPLE_IN bool sine_cosine(const Turner &k, u32x8 v, u32x8 &s, u32x8 &c, u32x8 &bad) {
    constexpr std::uint32_t kSignBit = 0x80000000u;
    for (int turns = 0;; ++turns) {
        const u32x8 over = (u32x8)((s32x8)size_of(v) > (s32x8)k.round);
        if (!any(over)) break;
        if (turns == 64) return false;
        const u32x8 below = (u32x8)((s32x8)v >> 31);
        v = pick(over, add(v, k.whole ^ (~below & kSignBit), bad), v);
    }
    {
        const u32x8 over = (u32x8)((s32x8)size_of(v) > (s32x8)k.half), below = (u32x8)((s32x8)v >> 31);
        v = pick(over, add(v, k.turned ^ (~below & kSignBit), bad), v);
    }
    const u32x8 over = (u32x8)((s32x8)size_of(v) > (s32x8)k.quarter), below = (u32x8)((s32x8)v >> 31);
    v = pick(over, add(pick(below, k.minus, k.plus), v ^ kSignBit, bad), v);
    const u32x8 x2 = mul(v, v, bad), x4 = mul(x2, x2, bad), x3 = mul(x2, v, bad), x5 = mul(x4, v, bad), x7 = mul(x4, x3, bad);
    const u32x8 x6 = mul(x4, x2, bad), x8 = mul(x4, x4, bad);
    s = madd(madd(madd(mul(v, k.sine[0], bad), x3, k.sine[1], bad), x5, k.sine[2], bad), x7, k.sine[3], bad);
    const u32x8 w0 = pick(over, k.cosine[1][0], k.cosine[0][0]), w1 = pick(over, k.cosine[1][1], k.cosine[0][1]);
    const u32x8 w2 = pick(over, k.cosine[1][2], k.cosine[0][2]), w3 = pick(over, k.cosine[1][3], k.cosine[0][3]);
    c = madd(madd(madd(madd(mul(k.one, pick(over, k.sign[1], k.sign[0]), bad), x2, w0, bad), x4, w1, bad), x6, w2, bad), x8, w3, bad);
    return true;
}

PEOPLE_IN u32x8 row(u32x8 m0, u32x8 m1, u32x8 m2, u32x8 x, u32x8 y, u32x8 z, u32x8 &bad) {
    return madd(madd(mul(m0, x, bad), m1, y, bad), m2, z, bad);
}

// Two bones: `angles` holds x, y, z and nothing of each. False: do it the old way.
PEOPLE_IN bool turn_two(const Turner &k, const Vu0Regs &r, u32x8 angles, u32x8 rows[3]) {
    u32x8 bad{}, s, c;
    if (!sine_cosine(k, angles, s, c, bad)) return false;
    const u32x8 z{};
    // The products with the ones of vf31 and with the -1 of vf30: the program does multiply.
    const u32x8 s1 = mul(s, k.one, bad), c1 = mul(c, k.one, bad), n1 = mul(s, all(r.vf[30].w[3]), bad);
    const u32x8 s0 = PEOPLE_LANES(s1, z, 0, 1, 2, 8), c0 = PEOPLE_LANES(c1, z, 0, 1, 2, 8), n0 = PEOPLE_LANES(n1, z, 0, 1, 2, 8);
    const u32x8 a0 = PEOPLE_LANES(c0, s0, 2, 10, 3, 3);  // (cos z, sin z, 0, 0)
    const u32x8 a1 = PEOPLE_LANES(n0, c0, 2, 10, 3, 3);  // (-sin z, cos z, 0, 0)
    const u32x4 vf0 = get(&r.vf[0]);
    const u32x8 a2 = both(__builtin_shufflevector(vf0, vf0, 1, 2, 3, 0), __builtin_shufflevector(vf0, vf0, 1, 2, 3, 0));  // (0 0 1 0)
    const u32x8 o = all(vf0[3]);
    const u32x8 b0 = row(a0, a1, a2, PEOPLE_SPREAD(c0, 1), z, PEOPLE_SPREAD(n0, 1), bad);  // by (cos y, 0, -sin y)
    const u32x8 b1 = row(a0, a1, a2, z, o, z, bad);                                        // by (0, 1, 0)
    const u32x8 b2 = row(a0, a1, a2, PEOPLE_SPREAD(s0, 1), z, PEOPLE_SPREAD(c0, 1), bad);  // by (sin y, 0, cos y)
    rows[0] = row(b0, b1, b2, o, z, z, bad);                                               // by (1, 0, 0)
    rows[1] = row(b0, b1, b2, z, PEOPLE_SPREAD(c0, 0), PEOPLE_SPREAD(s0, 0), bad);         // by (0, cos x, sin x)
    rows[2] = row(b0, b1, b2, z, PEOPLE_SPREAD(n0, 0), PEOPLE_SPREAD(c0, 0), bad);         // by (0, -sin x, cos x)
    return !any(bad);
}

constexpr std::uint32_t kBone = 144;

// `count` bones, all of them to be turned. A bit of the answer: that pair of bones could not be done.
PEOPLE_FAR std::uint32_t turn_run(const Turner &k, const Vu0Regs &r, std::uint8_t *const *bones, std::uint32_t count) {
    std::uint32_t failed = 0;
    const u32x4 xyz{~0u, ~0u, ~0u, 0u}, last = get(&r.vf[0]) & ~xyz;
    for (std::uint32_t n = 0; n < count; n += 2) {
        std::uint8_t *a = bones[n], *b = bones[n + 1 < count ? n + 1 : n];
        u32x8 rows[3];
        if (!turn_two(k, r, both(get(a) & xyz, get(b) & xyz), rows)) {
            failed |= 1u << (n / 2);
            continue;
        }
        const u32x4 pa = (get(a + 16) & xyz) | last, pb = (get(b + 16) & xyz) | last;
        for (int i = 0; i < 3; ++i) {
            put(a + 64 + 16 * i, low(rows[i]));
            put(b + 64 + 16 * i, high(rows[i]));
        }
        put(a + 112, pa);
        put(b + 112, pb);
    }
    return failed;
}

bool turner_of(const Vu0Regs &r, Turner &k) {
    const auto word = [&](int v, int lane) { return r.vf[v].w[lane]; };
    const auto limit = [](std::uint32_t w) { return all((w & 0x7F800000u) ? w & 0x7FFFFFFFu : 0u); };
    for (int n = 0; n < 4; ++n) {
        for (const int v : {21, 22, 23, 28, 29, 30, 31})
            if ((word(v, n) & 0x7F800000u) == 0x7F800000u) return false;
        if (word(31, n) != word(31, 0)) return false;
        k.sine[n] = all(word(28, n));
        k.cosine[0][n] = all(word(29, n));
        k.cosine[1][n] = all(fp::mul(word(29, n), word(30, n)));
    }
    k.round = limit(word(21, 3));
    k.half = limit(word(22, 3));
    k.quarter = limit(word(24, 3));
    k.whole = all(word(21, 3));
    k.turned = all(word(21, 0));
    k.plus = all(word(22, 0));
    k.minus = all(word(23, 0));
    k.one = k.sign[0] = all(word(31, 0));
    k.sign[1] = all(word(30, 0));
    return true;
}

void turned_before(Cpu &c, const std::uint8_t *bone, std::uint8_t *rows) {
    std::memcpy(&c.vu0.vf[1], bone, 16);
    std::memcpy(&c.vu0.vf[2], bone + 16, 16);
    vcallms(c, 80u);
    std::memcpy(rows, &c.vu0.vf[16], 64);
}

// Goes ahead in the loop over the bones: r6 counts to `end`, r7 points. The last bone is left to the game, whose own program then leaves
// the vector unit as it always does.
void turn_ahead(Cpu &c, std::uint32_t end) {
    if (!g_on || (c.vu0.status & 0xC0u) != 0xC0u) return;
    const std::uint32_t done = c.r[6].w[0], first = c.r[7].w[0];
    if (end > 256u || done + 2u >= end || (first & 15u)) return;
    const std::uint32_t count = end - 1u - done;
    std::uint8_t *base = room(first, (count + 1u) * kBone);
    Turner turner;
    if (!base || !turner_of(c.vu0, turner)) return;
    std::uint8_t *todo[64];
    std::uint32_t n = 0, k = 0;
    std::int32_t budget = c.budget;
    for (; k < count && n < 64; ++k) {
        std::uint8_t *bone = base + k * kBone;
        const std::int32_t cost = bone[140] ? 11 : 19;
        if (budget < cost) break;
        budget -= cost;
        if (!bone[140]) todo[n++] = bone;
    }
    if (!k) return;
    vuops::vu0_cut();
    const std::uint32_t failed = turn_run(turner, c.vu0, todo, n);
    vuops::vu0_usual();
    if (failed) [[unlikely]]
        for (std::uint32_t i = 0; i < n; ++i)
            if (failed >> (i / 2) & 1u) {
                turned_before(c, todo[i], todo[i] + 64);
                ++g_turned.left;
            }
    if (g_check) [[unlikely]]
        for (std::uint32_t i = 0; i < n; ++i) {
            std::uint8_t rows[64];
            turned_before(c, todo[i], rows);
            if (!same("a bone's rows", g_turned, todo[i] + 64, rows, 64)) std::memcpy(todo[i] + 64, rows, 64);
        }
    for (std::uint32_t i = 0; i < k; ++i) base[i * kBone + 140] = 0;  // the mark of a bone that was to be left as it is
    g_turned.taken += n;
    set32(c.r[6], done + k);
    set32(c.r[7], first + k * kBone);
    c.budget = budget;
}

// ---- 0023DE80: a bone's rows times those of all it hangs on, for the ones not in place yet

struct Joint {
    const std::uint8_t *local;   // the bone's own four rows
    const std::uint8_t *parent;  // null: nothing above it
    std::uint8_t *out;
};

// False: a lane at the top of the range.
PEOPLE_FAR bool place_run(const Joint *joints, std::uint32_t count, u32x4 &acc) {
    for (std::uint32_t n = 0; n < count; ++n) {
        const Joint &j = joints[n];
        const u32x8 a = get8(j.local), b = get8(j.local + 32);
        if (!j.parent) {
            put8(j.out, a);
            put8(j.out + 32, b);
            continue;
        }
        const u32x4 p0 = get(j.parent), p1 = get(j.parent + 16), p2 = get(j.parent + 32), p3 = get(j.parent + 48);
        const u32x8 m0 = both(p0, p0), m1 = both(p1, p1), m2 = both(p2, p2), m3 = both(p3, p3);
        u32x8 bad{};
        const u32x8 ra = madd(row(m0, m1, m2, PEOPLE_SPREAD(a, 0), PEOPLE_SPREAD(a, 1), PEOPLE_SPREAD(a, 2), bad), m3, PEOPLE_SPREAD(a, 3), bad);
        const u32x8 sb = row(m0, m1, m2, PEOPLE_SPREAD(b, 0), PEOPLE_SPREAD(b, 1), PEOPLE_SPREAD(b, 2), bad), rb = madd(sb, m3, PEOPLE_SPREAD(b, 3), bad);
        if (any(bad)) return false;
        put8(j.out, ra);
        put8(j.out + 32, rb);
        acc = high(sb);
    }
    return true;
}

PEOPLE_FAR void placed_before(const Joint &j, std::uint8_t *out, Vu0Regs &v) {
    if (!j.parent) {
        std::memcpy(&v.vf[1], j.local, 64);
        std::memcpy(out, j.local, 64);
        return;
    }
    std::memcpy(&v.vf[1], j.parent, 64);
    std::memcpy(&v.vf[5], j.local, 64);
    for (unsigned k = 0; k < 4; ++k) {
        vu::mulabc4<1>(v, 15u, 1u, v.vf[5 + k].w[0]);
        vu::maddabc4<1>(v, 15u, 2u, v.vf[5 + k].w[1]);
        vu::maddabc4<1>(v, 15u, 3u, v.vf[5 + k].w[2]);
        vu::maddbc4<1>(v, 15u, 9 + k, 4u, v.vf[5 + k].w[3]);
    }
    std::memcpy(out, &v.vf[9], 64);
}

}  // namespace

void turn_bones(Cpu &c) { turn_ahead(c, ld16(c.r[4].w[0] + 28u)); }
void turn_more_bones(Cpu &c) { turn_ahead(c, ld16(c.r[5].w[0] + 20u)); }

bool place_bone(Cpu &c) {
    if (!g_on || (c.vu0.status & 0xC0u) != 0xC0u) return false;
    constexpr std::uint32_t kMost = 32;
    std::uint32_t chain[kMost], height = 0;
    std::uint8_t *bones[kMost];
    std::uint8_t *kept = room(c.r[29].w[0] - 160u, 160u);
    if (!kept) return false;
    for (std::uint32_t bone = c.r[4].w[0]; bone;) {
        if (height == kMost || (bone & 15u) || !(bones[height] = room(bone, kBone))) return false;
        chain[height++] = bone;
        bone = at<std::uint32_t>(bones[height - 1], 136);
    }
    if (!height) return false;
    // From the top down: those already in place, then the ones to do.
    std::int32_t k = static_cast<std::int32_t>(height) - 1;
    for (; k >= 0 && bones[k][140]; --k) {}
    const std::int32_t ready = static_cast<std::int32_t>(height) - 1 - k;
    std::int32_t cost = 16 + 8 * static_cast<std::int32_t>(height) + 10 * ready;
    if (k >= 0) cost += ready ? 6 + 46 * (k + 1) : 6 + 22 + 46 * k;
    if (c.budget < cost) return false;
    Joint joints[kMost];
    std::uint32_t n = 0;
    if (k >= 0) {
        const std::uint32_t which = ld32(kScratchpadBase + 784u);  // two sets of places: this frame's and the last one's
        if (which > 1u) return false;
        std::uint8_t *above = nullptr;
        for (std::int32_t i = ready ? k + 1 : k; i >= 0; --i) {
            const std::uint32_t p = at<std::uint32_t>(bones[i], 128 + 4 * which);
            std::uint8_t *out = (p & 15u) ? nullptr : room(p, 64);
            if (!out) return false;
            if (i <= k) joints[n++] = {bones[i] + 64, above, out};
            above = out;
        }
        Vu0Regs shadow;
        if (g_check) shadow = c.vu0;
        u32x4 acc = get(&c.vu0.acc);
        vuops::vu0_cut();
        const bool fine = place_run(joints, n, acc);
        vuops::vu0_usual();
        if (!fine) [[unlikely]] {
            for (std::uint32_t i = 0; i < n; ++i) placed_before(joints[i], joints[i].out, c.vu0);
            ++g_placed.left;
        } else {
            const Joint &last = joints[n - 1];
            std::memcpy(&c.vu0.vf[1], last.parent ? last.parent : last.local, 64);
            if (last.parent) {
                std::memcpy(&c.vu0.vf[5], last.local, 64);
                std::memcpy(&c.vu0.vf[9], last.out, 64);
                put(&c.vu0.acc, acc);
                vu::macro_flags(c.vu0, c.vu0.vf[12], 15u);
            }
            if (g_check) [[unlikely]] {
                for (std::uint32_t i = 0; i < n; ++i) {
                    std::uint8_t old[64];
                    placed_before(joints[i], old, shadow);
                    if (!same("a bone's place", g_placed, joints[i].out, old, 64)) std::memcpy(joints[i].out, old, 64);
                }
                same("the vector unit", g_placed, &c.vu0.vf[1], &shadow.vf[1], 12 * 16);
                same("the accumulator", g_placed, &c.vu0.acc, &shadow.acc, 16);
                same("the flags", g_placed, &c.vu0.mac, &shadow.mac, 8);
            }
        }
        for (std::int32_t i = k; i >= 0; --i) bones[i][140] = 1;
    }
    std::memcpy(kept, chain, 4 * height);  // where the game keeps the way up
    g_placed.taken += n;
    c.budget -= cost;
    return true;
}

// ---- 001ECB20: every pair of people is looked at, and who stands too close is moved. For each pair the game works out an angle first, with
// a vector program, and needs it only when one of the two is no person on foot; then it asks how far apart they are. Here the pairs that are
// passed over are passed over: r19 is the other one, r16 the number, r20 the one it is about. The last one is left to the game.
void keep_apart(Cpu &c) {
    constexpr std::uint32_t kPerson = 736;
    const std::int64_t first = c.r[16].sd[0];
    if (!g_on || first <= 0 || first > 1024) return;
    std::int32_t left = static_cast<std::int32_t>(first);
    const std::uint32_t me = c.r[20].w[0], span = static_cast<std::uint32_t>(left) * kPerson;
    std::uint32_t other = c.r[19].w[0];
    if (((me | other) & 15u) || other < span) return;
    const std::uint8_t *a = room(me, kPerson), *b = room(other - span, span + kPerson), *stack = room(c.r[29].w[0], 160), *kinds = room(ld32(c.r[28].w[0] - 30424u), 256 * 160);
    if (!a || !b || !stack || !kinds) return;
    b += span;
    const std::uint32_t mine = a[0x221], my_state = at<std::uint32_t>(a, 0x264), my_side = a[0x239];
    const std::int64_t my_kind = c.r[18].sd[0];
    const bool special = at<std::uint16_t>(a, 0x1B0) == 0x60;
    const float ax = at<float>(stack, 144), az = at<float>(stack, 152), ar = std::bit_cast<float>(c.f[20]);
    const float ground = std::fabs(ax) + std::fabs(az) + std::fabs(ar);
    std::int32_t budget = c.budget;
    for (; left > 0; --left, other -= kPerson, b -= kPerson) {
        const std::uint32_t theirs = b[0x221];
        std::int32_t cost;
        // The tests in the game's order, and what it counts for each up to the one that fails.
        const bool passed = [&]() PEOPLE_HERE {
            if (!theirs) { cost = 4; return true; }
            const std::uint32_t state = at<std::uint32_t>(b, 0x264);
            if (state & 0x10000000u) { cost = 9; return true; }
            if (a == b) { cost = 11; return true; }
            if (!b[0x20B]) { cost = 14; return true; }
            const std::int64_t kind = (theirs & 1u) ? 0 : (theirs & 2u) ? 1 : 2;
            cost = kind ? 24 : 21;
            if (kind < my_kind) return true;
            cost += 4;
            if (mine & 1u) {
                cost += 4;
                if (theirs & 6u) {
                    cost += 4;
                    if (special) { cost += 2; return true; }
                } else {
                    cost += 4;
                    if (b[0x223] < 244u) return true;
                    cost += 5;
                    if (my_state & 0xC0000000u) {
                        cost += 4;
                        if (!(state & 0xC0000000u)) return true;
                        cost += 1;
                    }
                    cost += 5;
                    if (my_side < b[0x239]) return true;
                    cost += 1;
                }
            }
            if ((mine & 6u) || !(theirs & 1u)) return false;  // here the angle counts
            cost += 22 + 4 + 12 + 12;
            const float bx = at<float>(b, 0), bz = at<float>(b, 8), r = ar + at<float>(kinds + b[0x20A] * 160u, 0x88);
            const float slack = (ground + std::fabs(bx) + std::fabs(bz) + std::fabs(r)) * 0x1p-20f, dx = std::fabs(ax - bx), dz = std::fabs(az - bz);
            if (dx > r + slack) return true;
            if (!(dx < r - slack)) return false;
            cost += 11;
            if (dz > r + slack) return true;
            if (!(dz < r - slack)) return false;
            cost += 22;
            const float reach = r * 1.00001f + slack;
            return dx * dx + dz * dz > reach * reach;
        }();
        if (!passed || budget < cost + 4) break;
        if (g_check && cost >= 71) [[unlikely]] {
            // The same three questions with the game's own arithmetic.
            std::uint32_t flags = 0;
            const std::uint32_t radius = fp::ee::add(flags, c.f[20], at<std::uint32_t>(kinds + b[0x20A] * 160u, 0x88));
            const std::uint32_t x = fp::ee::sub(flags, at<std::uint32_t>(stack, 144), at<std::uint32_t>(b, 0)) & 0x7FFFFFFFu;
            const std::uint32_t z = fp::ee::sub(flags, at<std::uint32_t>(stack, 152), at<std::uint32_t>(b, 8)) & 0x7FFFFFFFu;
            const std::int32_t tail = fp::key(x) > fp::key(radius) ? 0 : fp::key(z) > fp::key(radius) ? 11 : 33;
            const double away = std::hypot(static_cast<double>(std::bit_cast<float>(x)), static_cast<double>(std::bit_cast<float>(z)));
            const std::uint32_t here = 1, there = tail != 33 || away >= static_cast<double>(std::bit_cast<float>(radius));
            same("a pair", g_pairs, &here, &there, 4);
        }
        budget -= cost + 4;
    }
    g_pairs.taken += static_cast<std::uint64_t>(first - left);
    ++g_pairs.left;
    if (left == first) return;
    set32(c.r[16], static_cast<std::uint32_t>(left));
    set32(c.r[19], other);
    c.budget = budget;
}

}  // namespace ps2::people
