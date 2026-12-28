// The people's models on the vector unit: VU1 program 2E8B26F01C7A05BF (at 0x540), which moves every corner of a soldier with one to three bones,
// lights it, brings it onto the screen and notes which corners lie outside. With 124 people in the picture it was half of the vector thread's
// work. Here the same is done with the PC's own arithmetic, the corner and its normal side by side: bit for bit the same words in the unit's memory.
// The translated program (recomp/vurecomp_gen.cpp) asks at the head of its loop; the last corner of a lot is always left to it, so that every
// register and flag it leaves behind is its own. Whatever is out of the ordinary (a corner beside the eye, bones or corners at odd places, the
// lots that are given a mirrored picture) is left to it as well.
// PS2_PEOPLE=0: off. PS2_PEOPLE_CHECK=1: nothing is done here, only foretold, and compared with what the program then does itself.
#include "ps2/people_vu.hpp"
#include "ps2/vu_ops.hpp"

#if defined(__AVX2__)
#include <immintrin.h>
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ps2::people {

#if PS2_VU_DAZ
namespace {

#define SKIN_IN inline __attribute__((always_inline))

const bool g_on = [] { const char *v = std::getenv("PS2_PEOPLE"); return !v || v[0] != '0'; }();
const bool g_check = std::getenv("PS2_PEOPLE_CHECK") != nullptr;

template <typename T> SKIN_IN T at(const std::uint8_t *p) {
    T v;
    std::memcpy(&v, p, sizeof v);
    return v;
}
SKIN_IN __m128i raw(const void *p) { return _mm_loadu_si128(static_cast<const __m128i *>(p)); }
// As vuops::vclamp: what the console has above a PC float's range becomes the largest float.
SKIN_IN __m128 kept(__m128i x) {
    return _mm_castsi128_ps(_mm_min_epi32(_mm_min_epu32(x, _mm_set1_epi32(static_cast<int>(0xFF7FFFFFu))), _mm_set1_epi32(0x7F7FFFFF)));
}

// A normal (low half) and a place (high half), done with the same instructions. The body that calls runs with the rounding toward zero and
// denormals counting as zero (kMxcsrVu), so no result is an infinity and nothing has to be cut.
#if defined(__AVX2__)
using Two = __m256;
SKIN_IN Two two(const void *low, const void *high) {
    const __m256i x = _mm256_inserti128_si256(_mm256_castsi128_si256(raw(low)), raw(high), 1);
    return _mm256_castsi256_ps(_mm256_min_epi32(_mm256_min_epu32(x, _mm256_set1_epi32(static_cast<int>(0xFF7FFFFFu))), _mm256_set1_epi32(0x7F7FFFFF)));
}
template <int K> SKIN_IN Two times(Two row, Two v) { return _mm256_mul_ps(row, _mm256_shuffle_ps(v, v, K * 0x55)); }
SKIN_IN Two plus(Two a, Two b) { return _mm256_add_ps(a, b); }
SKIN_IN Two high_of(Two low, Two high) { return _mm256_blend_ps(low, high, 0xF0); }
SKIN_IN __m128 normal_of(Two a) { return _mm256_castps256_ps128(a); }
SKIN_IN __m128 place_of(Two a) { return _mm256_extractf128_ps(a, 1); }
#else
struct Two {
    __m128 low, high;
};
SKIN_IN Two two(const void *low, const void *high) { return {kept(raw(low)), kept(raw(high))}; }
template <int K> SKIN_IN Two times(Two row, Two v) {
    return {_mm_mul_ps(row.low, _mm_shuffle_ps(v.low, v.low, K * 0x55)), _mm_mul_ps(row.high, _mm_shuffle_ps(v.high, v.high, K * 0x55))};
}
SKIN_IN Two plus(Two a, Two b) { return {_mm_add_ps(a.low, b.low), _mm_add_ps(a.high, b.high)}; }
SKIN_IN Two high_of(Two low, Two high) { return {low.low, high.high}; }
SKIN_IN __m128 normal_of(Two a) { return a.low; }
SKIN_IN __m128 place_of(Two a) { return a.high; }
#endif

constexpr unsigned kNormals = 16, kPlaces = 296;  // a bone's rows in the unit's memory, from its number on: three for normals, four for places

SKIN_IN Two row(const std::uint8_t *mem, unsigned bone, unsigned k) { return two(mem + (bone + kNormals + k) * 16u, mem + (bone + kPlaces + k) * 16u); }
template <bool First> SKIN_IN Two by_bone(Two sum, const std::uint8_t *mem, unsigned bone, const std::uint8_t *corner) {
    const Two v = two(corner, corner + 16);
    Two a = times<0>(row(mem, bone, 0), v);
    if constexpr (!First) a = plus(sum, a);
    a = plus(a, times<1>(row(mem, bone, 1), v));
    a = plus(a, times<2>(row(mem, bone, 2), v));
    return high_of(a, plus(a, times<3>(row(mem, bone, 3), v)));  // (the normal has only three; what lies in its fourth row does not matter)
}

SKIN_IN __m128i whole(__m128 f) {  // as vuops::vftoi
    return _mm_xor_si128(_mm_cvttps_epi32(f), _mm_castps_si128(_mm_cmpge_ps(f, _mm_set1_ps(2147483648.0f))));
}
constexpr std::uint8_t kSpread[8] = {0, 1, 4, 5, 16, 17, 20, 21};
SKIN_IN std::uint32_t outside(__m128 v, __m128 limit) {  // CLIP's six bits
    const unsigned above = static_cast<unsigned>(_mm_movemask_ps(_mm_cmpgt_ps(v, limit))) & 7u;
    const unsigned below = static_cast<unsigned>(_mm_movemask_ps(_mm_cmplt_ps(v, _mm_xor_ps(limit, _mm_set1_ps(-0.0f))))) & 7u;
    return kSpread[above] | static_cast<std::uint32_t>(kSpread[below]) << 1;
}

// How things stand at the head of the loop.
struct Stand {
    unsigned done = 0, next = 0;  // corners, and where the next one's words begin
    std::uint32_t clip = 0;
    const std::uint8_t *second = nullptr;  // the last corner's words for a second bone
    std::uint16_t third = 0;
    bool had_third = false;
};

// `todo` corners from the one the loop is at on, their words to `out`.
Stand run(const Vu0Regs &r, const std::uint8_t *mem, const SkinNumbers &n, unsigned todo, std::uint8_t *out) {
    Stand s;
    s.clip = r.clip;
    const unsigned end = n.i13;  // what is read lies before what is written
    unsigned p = n.i7 - 3u;
    s.next = p;
    const unsigned last_bone = end - (kPlaces + 4u);
    const __m128 l0 = kept(raw(&r.vf[12])), l1 = kept(raw(&r.vf[13])), l2 = kept(raw(&r.vf[14])), l3 = kept(raw(&r.vf[15])), most = kept(raw(&r.vf[29]));
    const __m128i alpha = raw(&r.vf[19]), beside = raw(&r.vf[25]);
    const __m128 guard = kept(beside);
    const __m128 size = _mm_andnot_ps(_mm_set1_ps(-0.0f), _mm_castsi128_ps(raw(&r.vf[2])));
    const __m128 limit = _mm_shuffle_ps(size, size, 0xFF), one = _mm_set_ss(1.0f), none = _mm_setzero_ps();
    const std::uint32_t third_word = r.vf[2].w[2], cut = static_cast<std::uint16_t>(n.i15 + n.i10);
    for (; s.done < todo; ++s.done) {
        const std::uint8_t *h = mem + p * 16u;
        const std::uint16_t more = static_cast<std::uint16_t>(at<std::uint16_t>(h + 12) - 1u);
        const unsigned bones = more == 0 ? 1u : more == 1 ? 2u : 3u, words = 1u + 2u * bones, first = at<std::uint16_t>(h + 28);
        if (p + words + 3u > end || first > last_bone) break;
        if (at<std::uint16_t>(h + words * 16u + 28) > last_bone) break;  // the next one's first bone, which the loop loads ahead
        Two a = by_bone<true>(Two{}, mem, first, h + 16);
        if (bones > 1) {
            const unsigned second = at<std::uint16_t>(h + 60);
            if (second > last_bone) break;
            a = by_bone<false>(a, mem, second, h + 48);
            if (bones > 2) {
                const unsigned third = at<std::uint16_t>(h + 92);
                if (third > last_bone) break;
                a = by_bone<false>(a, mem, third, h + 80);
                s.third = static_cast<std::uint16_t>(third), s.had_third = true;
            }
            s.second = h + 48;
        }
        const __m128 place = place_of(a), w = _mm_shuffle_ps(place, place, 0xFF);
        const std::uint32_t far = (static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_castps_si128(w))) >> 23) & 0xFFu;
        if (far - 1u >= 252u) break;  // no plain division (vuops::vdivz)
        // light
        const __m128 facing = _mm_max_ps(normal_of(a), none);
        __m128 light = _mm_mul_ps(l0, _mm_shuffle_ps(facing, facing, 0x00));
        light = _mm_add_ps(light, _mm_mul_ps(l1, _mm_shuffle_ps(facing, facing, 0x55)));
        light = _mm_add_ps(light, _mm_mul_ps(l2, _mm_shuffle_ps(facing, facing, 0xAA)));
        light = _mm_min_ps(_mm_add_ps(light, l3), most);
        // outside?
        const __m128 d = _mm_mul_ps(guard, w);
        const __m128 moved = _mm_sub_ps(place, _mm_shuffle_ps(d, d, 0xAA));
        const __m128 e = _mm_blend_ps(moved, _mm_castsi128_ps(beside), 0xC);
        s.clip = ((s.clip << 6) | outside(place, limit)) & 0xFFFFFFu;
        s.clip = ((s.clip << 6) | outside(e, _mm_andnot_ps(_mm_set1_ps(-0.0f), _mm_shuffle_ps(d, d, 0xFF)))) & 0xFFFFFFu;
        const std::uint32_t flag = s.clip & 0x40F40Fu ? cut : static_cast<std::uint16_t>(at<std::uint16_t>(h + 8) + n.i10);
        // onto the screen
        __m128 q = _mm_div_ss(one, w);
        q = _mm_shuffle_ps(q, q, 0);
        const __m128i spot = whole(_mm_mul_ps(_mm_mul_ps(place, q), _mm_set1_ps(16.0f)));
        std::memcpy(out, h, 8);
        std::memcpy(out + 8, &third_word, 4);
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out + 16), _mm_blend_epi16(whole(light), alpha, 0xC0));
        _mm_storeu_si128(reinterpret_cast<__m128i *>(out + 32), _mm_insert_epi32(spot, static_cast<int>(flag), 3));
        out += 48;
        p += words;
        s.next = p;
    }
    return s;
}

// The registers as the loop has them at its head after that.
void settle(Vu0Regs &r, const std::uint8_t *mem, SkinNumbers &n, const Stand &s) {
    const std::uint8_t *h = mem + s.next * 16u;
    std::memcpy(&r.vf[2], h, 8);
    std::memcpy(&r.vf[3], h + 16, 12);
    std::memcpy(&r.vf[1], h + 32, 16);
    if (s.second) {
        std::memcpy(&r.vf[16], s.second, 12);
        std::memcpy(&r.vf[17], s.second + 16, 16);
    }
    n.i3 = static_cast<std::uint16_t>(at<std::uint16_t>(h + 12) - 1u);
    n.i6 = at<std::uint16_t>(h + 8);
    n.i4 = at<std::uint16_t>(h + 28);
    n.i7 = static_cast<std::uint16_t>(s.next + 3u);
    n.i9 = static_cast<std::uint16_t>(n.i15 + n.i10);
    if (s.had_third) n.i2 = s.third;
    n.i11 = static_cast<std::uint16_t>(n.i11 - s.done);
    n.i13 = static_cast<std::uint16_t>(n.i13 + 3u * s.done);
    for (unsigned k = 0; k < 3; ++k) std::memcpy(&r.vf[26 + k], mem + (n.i4 + kNormals + k) * 16u, 16);
    for (unsigned k = 0; k < 4; ++k) std::memcpy(&r.vf[20 + k], mem + (n.i4 + kPlaces + k) * 16u, 16);
    alignas(16) float facing[4];
    _mm_store_ps(facing, normal_of(by_bone<true>(Two{}, mem, n.i4, h + 16)));
    std::memcpy(&r.vf[19], facing, 12);
    r.clip = s.clip;
}

// PS2_PEOPLE_CHECK: what was foretold for one corner, looked at when the program comes round again.
struct Foretold {
    bool open = false;
    Vu0Regs r;
    SkinNumbers n;
    std::uint8_t words[48];
    unsigned place = 0;
};
thread_local Foretold g_foretold;

__attribute__((noinline)) void check(const Vu0Regs &r, const std::uint8_t *mem, const SkinNumbers &n) {
    static std::uint64_t compared = 0, wrong = 0, left = 0, bones[4] = {};
    Foretold &f = g_foretold;
    if (f.open && n.i13 == f.place + 3u) {
        f.open = false;
        bool good = !std::memcmp(f.words, mem + f.place * 16u, 48) && !std::memcmp(&f.n, &n, sizeof n) && f.r.clip == r.clip;
        const auto zero = [](std::uint32_t x) { return x & 0x7F800000u ? x : x & 0x80000000u; };
        for (int k : {1, 2, 3, 16, 17, 20, 21, 22, 23, 26, 27, 28})
            if (std::memcmp(&f.r.vf[k], &r.vf[k], 16)) good = false;
        for (int k = 0; k < 4; ++k) good = good && zero(f.r.vf[19].w[k]) == zero(r.vf[19].w[k]);
        if (!good && ++wrong <= 5) {
            std::fprintf(stderr, "[people] a corner came out otherwise:");
            for (int k = 0; k < 12; ++k) std::fprintf(stderr, " %08X/%08X", at<std::uint32_t>(f.words + 4 * k), at<std::uint32_t>(mem + f.place * 16u + 4 * k));
            std::fprintf(stderr, "; clip %06X/%06X, next corner's %08X %08X %08X/%08X %08X %08X\n", f.r.clip, r.clip, f.r.vf[19].w[0], f.r.vf[19].w[1], f.r.vf[19].w[2], r.vf[19].w[0], r.vf[19].w[1], r.vf[19].w[2]);
        }
        if (++compared % 1000000u == 0)
            std::fprintf(stderr, "[people] corners: %llu compared (one bone %llu, two %llu, three %llu), %llu wrong, %llu left to the game\n", static_cast<unsigned long long>(compared), static_cast<unsigned long long>(bones[1]),
                         static_cast<unsigned long long>(bones[2]), static_cast<unsigned long long>(bones[3]), static_cast<unsigned long long>(wrong), static_cast<unsigned long long>(left));
    }
    f.open = false;
    std::memcpy(f.words, mem + n.i13 * 16u, 48);
    static const bool fault = std::getenv("PS2_PEOPLE_FAULT") != nullptr;  // rounds the usual way, to see that the comparison notices
    const unsigned csr = _mm_getcsr();
    if (fault) _mm_setcsr(csr & ~vuops::kMxcsrRoundZero);
    const Stand s = run(r, mem, n, 1, f.words);
    if (fault) _mm_setcsr(csr);
    if (!s.done) {
        ++left;
        return;
    }
    ++bones[s.had_third ? 3 : s.second ? 2 : 1];
    f.open = true, f.place = n.i13;
    f.r = r, f.n = n;
    settle(f.r, mem, f.n, s);
}

}  // namespace

bool skin(Vu0Regs &r, std::uint8_t *mem, SkinNumbers &n) {
    if (!g_on || n.i5 || n.i11 > 200u || r.vf[0].w[3] != 0x3F800000u) return false;
    if (n.i7 < 3u || n.i13 < 600u || n.i7 >= n.i13 || n.i13 + 3u * (n.i11 - 1u) > 1024u) return false;
    if (g_check) [[unlikely]] {
        check(r, mem, n);
        return false;
    }
    const Stand s = run(r, mem, n, n.i11 - 1u, mem + n.i13 * 16u);
    if (!s.done) return false;
    settle(r, mem, n, s);
    return true;
}
#else
bool skin(Vu0Regs &, std::uint8_t *, SkinNumbers &) { return false; }
#endif

}  // namespace ps2::people
