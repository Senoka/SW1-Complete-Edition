// EXIT on the title menu (tools/graphics_code.py, import_section): the two pictures of the word, and the end of the program.
//
// The game has no picture of it in the size of this menu. E, I and T come from the menu's own words (STORY MODE, FIGHT), and the X from the
// word EXIT of the page where weapons are put on (file 4 of the archive on the disc): the same letters, half as high. That word also says how
// far apart they stand. The dark rim of the chosen one and the light glow of the others are drawn around them as the game's are.
#include "ps2/disc.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <utility>
#include <vector>

namespace ps2::title_page {
namespace {

using u32 = std::uint32_t;
using u8 = std::uint8_t;

constexpr u32 kPlace = 0x08AF0000u;                     // our archive: two pictures
constexpr u32 kFiles = 0x00338EF0u, kLettersFile = 4;   // the game's list of its archive (first sector, how many), and the file with EXIT
constexpr int kPictures = 42, kWide = 256, kHigh = 56, kSmallWide = 144, kSmallHigh = 40;

struct Ink {  // how much of each dot is letter, 0 to 1
    int width = 0, height = 0;
    std::vector<float> dots;
    float at(int x, int y) const { return x < 0 || y < 0 || x >= width || y >= height ? 0.0f : dots[static_cast<std::size_t>(y * width + x)]; }
};

// A picture of the game (TIM2: its head at `head`), read through `word`; the letters are its light, solid dots.
template <class Read>
Ink ink_of(const Read &byte, u32 head, int rows) {
    const auto word = [&](u32 at) { return static_cast<u32>(byte(at)) | static_cast<u32>(byte(at + 1)) << 8 | static_cast<u32>(byte(at + 2)) << 16 | static_cast<u32>(byte(at + 3)) << 24; };
    const u32 image = word(head + 8), from = head + (word(head + 12) & 0xFFFFu), colours = from + image, kind = word(head + 16);
    const bool four = kind >> 24 == 4, swapped = !four && !(kind >> 16 & 128u);
    Ink ink;
    ink.width = static_cast<int>(word(head + 20) & 0xFFFFu), ink.height = std::min(rows, static_cast<int>(word(head + 20) >> 16));
    if (ink.width <= 0 || ink.width > 1024 || ink.height <= 0 || ink.height > 512 || (kind >> 24 != 4 && kind >> 24 != 5)) return {};
    ink.dots.resize(static_cast<std::size_t>(ink.width * ink.height));
    for (std::size_t i = 0; i < ink.dots.size(); ++i) {
        const u32 n = static_cast<u32>(i);
        u32 index = four ? byte(from + n / 2) >> (4 * (n & 1)) & 15u : byte(from + n);
        if (swapped) index = (index & ~0x18u) | (index & 8u) << 1 | (index & 16u) >> 1;
        const u32 colour = word(colours + 4 * index);
        ink.dots[i] = static_cast<float>(colour & 255u) * static_cast<float>(std::min(colour >> 24, 128u)) / (192.0f * 128.0f);
    }
    return ink;
}

struct Letter {
    int left = 0, top = 0, right = -1, bottom = -1;
    std::map<std::pair<int, int>, float> dots;  // with the soft ones at its edge
    bool found() const { return right >= left; }
};
// The letter met first going right from x in row y: all solid dots that hang together.
Letter letter_at(const Ink &ink, int x, int y) {
    Letter l;
    while (x < ink.width && ink.at(x, y) < 0.5f) ++x;
    if (x >= ink.width) return l;
    std::vector<std::pair<int, int>> open{{x, y}};
    std::map<std::pair<int, int>, bool> seen{{{x, y}, true}};
    l.left = l.right = x, l.top = l.bottom = y;
    while (!open.empty()) {
        const auto [cx, cy] = open.back();
        open.pop_back();
        l.left = std::min(l.left, cx), l.right = std::max(l.right, cx), l.top = std::min(l.top, cy), l.bottom = std::max(l.bottom, cy);
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                l.dots[{cx + i, cy + j}] = ink.at(cx + i, cy + j);
                if (ink.at(cx + i, cy + j) >= 0.35f && !seen.count({cx + i, cy + j})) seen[{cx + i, cy + j}] = true, open.push_back({cx + i, cy + j});
            }
    }
    return l;
}
bool sized(const Letter &l, int wide_least, int wide_most, int high_least, int high_most) {
    const int w = l.right - l.left + 1, h = l.bottom - l.top + 1;
    return l.found() && w >= wide_least && w <= wide_most && h >= high_least && h <= high_most;
}

// How far each dot is from the nearest solid one, up to `reach`.
std::vector<float> distances(const Ink &ink, int reach) {
    std::vector<float> far(ink.dots.size(), 99.0f);
    for (int y = 0; y < ink.height; ++y)
        for (int x = 0; x < ink.width; ++x) {
            if (ink.at(x, y) < 0.5f) continue;
            for (int j = std::max(0, y - reach); j <= std::min(ink.height - 1, y + reach); ++j)
                for (int i = std::max(0, x - reach); i <= std::min(ink.width - 1, x + reach); ++i) {
                    float &f = far[static_cast<std::size_t>(j * ink.width + i)];
                    f = std::min(f, std::hypot(static_cast<float>(i - x), static_cast<float>(j - y)));
                }
        }
    return far;
}

// A picture as the game has them: the head of one of the same size, 16 x 16 colours (how much letter, how solid), the dots.
std::vector<u8> picture(u32 pattern, const Ink &ink, const std::vector<float> &solid, bool chosen) {
    std::vector<u8> out;
    for (u32 i = 0; i < 64; ++i) out.push_back(ld8(pattern + i));
    const bool swapped = !(ld32(pattern + 16u + 16u) >> 16 & 128u);
    for (std::size_t i = 0; i < ink.dots.size(); ++i)
        out.push_back(static_cast<u8>(static_cast<int>(std::clamp(ink.dots[i], 0.0f, 1.0f) * 15.0f + 0.5f) << 4 | static_cast<int>(std::clamp(solid[i], 0.0f, 1.0f) * 15.0f + 0.5f)));
    for (u32 n = 0; n < 256; ++n) {
        const u32 i = swapped ? (n & ~0x18u) | (n & 8u) << 1 | (n & 16u) >> 1 : n;
        const float v = static_cast<float>(i >> 4) / 15.0f, a = static_cast<float>(i & 15u) / 15.0f, light = chosen ? 192.0f * v : 141.0f * (1.0f - v) + 27.0f * v;
        out.push_back(static_cast<u8>(light + 0.5f)), out.push_back(static_cast<u8>(light + 0.5f)), out.push_back(static_cast<u8>(light + (chosen ? 8.0f * (1.0f - v) : 0.0f) + 0.5f));
        out.push_back(static_cast<u8>(a * (chosen ? 128.0f : 83.0f) + 0.5f));
    }
    return out;
}

std::vector<u8> make(u32 archive) {
    if (ld32(archive) != kPictures) return {};
    const auto head = [&](u32 n) { return archive + ld32(archive + 4u + 4u * n); };
    const auto here = [](u32 at) { return ld8(at); };
    const Ink fight = ink_of(here, head(8) + 16u, kHigh), story = ink_of(here, head(12) + 16u, kHigh);
    const Letter e = letter_at(story, 219, 25), i = letter_at(fight, 95, 25), t = letter_at(fight, 164, 30);

    const auto file = disc::find("\\LDAT_NA.BNS;1");
    const u32 sectors = ld32(kFiles + 8u * kLettersFile + 4u);
    if (!file || sectors < 64u || sectors > 512u) return {};
    std::vector<u8> sheet(sectors * 2048u);
    if (!disc::read(file->sector + ld32(kFiles + 8u * kLettersFile), sectors, sheet.data()) || std::memcmp(sheet.data(), "TIM2", 4) != 0) return {};
    const Ink exit = ink_of([&](u32 at) { return at < sheet.size() ? sheet[at] : u8{0}; }, sheet[5] == 1 ? 128u : 16u, 34);
    const Letter e4 = letter_at(exit, 698, 14), x4 = letter_at(exit, 720, 14), i4 = letter_at(exit, 738, 14), t4 = letter_at(exit, 752, 14);
    if (!sized(e, 24, 30, 34, 40) || !sized(i, 15, 22, 34, 40) || !sized(t, 19, 26, 34, 40) || !sized(e4, 16, 22, 16, 21) || !sized(x4, 17, 24, 16, 21) || !sized(i4, 7, 13, 16, 21) || !sized(t4, 14, 20, 16, 21)) return {};

    Ink word;
    word.width = kWide, word.height = kHigh, word.dots.assign(kWide * kHigh, 0.0f);
    const float across = static_cast<float>(e.right - e.left + 1) / static_cast<float>(e4.right - e4.left + 1), down = static_cast<float>(e.bottom - e.top + 1) / static_cast<float>(x4.bottom - x4.top + 1);
    const float left = (static_cast<float>(kWide) - static_cast<float>(t4.right - e4.left + 1) * across) / 2.0f;
    const auto put = [&](const Letter &l, const Letter &small) {
        const int by = static_cast<int>(std::lround(left + static_cast<float>(small.left - e4.left) * across)) - l.left;
        for (const auto &[at, v] : l.dots)
            if (const int x = at.first + by, y = at.second; x >= 0 && x < kWide && y >= 0 && y < kHigh) word.dots[static_cast<std::size_t>(y * kWide + x)] = std::max(word.dots[static_cast<std::size_t>(y * kWide + x)], v);
    };
    put(e, e4), put(i, i4), put(t, t4);
    const auto of_x = [&](int x, int y) {
        const auto found = x4.dots.find({x, y});
        return found == x4.dots.end() ? 0.0f : found->second;
    };
    for (int y = 0; y < kHigh; ++y)
        for (int x = 0; x < kWide; ++x) {
            const float u = (static_cast<float>(x) + 0.5f - left - static_cast<float>(x4.left - e4.left) * across) / across + static_cast<float>(x4.left) - 0.5f, v = (static_cast<float>(y - e.top) + 0.5f) / down + static_cast<float>(x4.top) - 0.5f;
            const int a = static_cast<int>(std::floor(u)), b = static_cast<int>(std::floor(v));
            const float f = u - static_cast<float>(a), g = v - static_cast<float>(b);
            const float soft = (of_x(a, b) * (1 - f) + of_x(a + 1, b) * f) * (1 - g) + (of_x(a, b + 1) * (1 - f) + of_x(a + 1, b + 1) * f) * g;
            float &to = word.dots[static_cast<std::size_t>(y * kWide + x)];
            to = std::max(to, std::clamp((soft - 0.58f) * 1.9f + 0.5f, 0.0f, 1.0f));  // (twice as large it would be soft: its edge is made as sharp as the others')
        }

    std::vector<float> solid = distances(word, 8);
    for (std::size_t n = 0; n < solid.size(); ++n) solid[n] = std::max(word.dots[n], std::pow(std::clamp((8.0f - solid[n]) / 5.0f, 0.0f, 1.0f), 1.3f));

    Ink small;
    small.width = kSmallWide, small.height = kSmallHigh, small.dots.assign(kSmallWide * kSmallHigh, 0.0f);
    constexpr float kLess = 0.58f;
    for (int y = 0; y < kSmallHigh; ++y)
        for (int x = 0; x < kSmallWide; ++x) {
            float sum = 0;
            for (int n = 0; n < 16; ++n)
                sum += word.at(static_cast<int>((static_cast<float>(x - kSmallWide / 2) + (static_cast<float>(n % 4) + 0.5f) / 4.0f) / kLess + static_cast<float>(kWide / 2)),
                               static_cast<int>(std::floor((static_cast<float>(y - kSmallHigh / 2) + (static_cast<float>(n / 4) + 0.5f) / 4.0f) / kLess + static_cast<float>(e.top + e.bottom) / 2.0f + 0.5f)));
            small.dots[static_cast<std::size_t>(y * kSmallWide + x)] = std::min(1.0f, sum / 16.0f * 1.3f);
        }
    std::vector<float> glow = distances(small, 7);
    for (std::size_t n = 0; n < glow.size(); ++n) glow[n] = std::max(small.dots[n], std::pow(std::clamp((6.0f - glow[n]) / 4.5f, 0.0f, 1.0f), 1.2f));

    std::vector<u8> out(16, 0);
    const auto set = [&out](std::size_t at, u32 v) { std::memcpy(out.data() + at, &v, 4); };
    set(0, 2);
    set(4, static_cast<u32>(out.size()));
    const std::vector<u8> large = picture(head(18), word, solid, true), other = picture(head(30), small, glow, false);
    out.insert(out.end(), large.begin(), large.end());
    out.resize((out.size() + 15) & ~std::size_t{15}, 0);
    set(8, static_cast<u32>(out.size()));
    out.insert(out.end(), other.begin(), other.end());
    out.resize((out.size() + 3) & ~std::size_t{3}, 0);
    return out;
}

std::uint64_t g_leave = 0;  // the picture with which the program ends, 0: it goes on
}  // namespace

// System calls 0xAB (a0 the menu's archive: where the two pictures are, 0: there are none) and 0xAC (EXIT was chosen).
u32 call(u32 kind, u32 a0) {
    if (kind) {
        if (!g_leave) g_leave = frames_run() + 30;  // the sound of the choice is heard, and the picture is nearly dark by then
        return 0;
    }
    static std::vector<u8> made;
    static bool tried = false;
    if (!tried) {
        tried = true, made = make(a0);
        if (made.empty()) std::fprintf(stderr, "[title] no lettering for EXIT: the game's pictures are not as expected\n");
    }
    if (made.empty()) return 0;
    if (ld32(kPlace) != 2 || ld32(kPlace + 8u) != static_cast<u32>(made[8] | made[9] << 8 | made[10] << 16 | made[11] << 24))
        for (std::size_t i = 0; i < made.size(); i += 4) {
            u32 v = 0;
            std::memcpy(&v, made.data() + i, 4);
            st32(kPlace + static_cast<u32>(i), v);
        }
    return kPlace;
}

void frame() {
    if (!g_leave || frames_run() < g_leave) return;
    flush_memory_card();  // as when the window is closed
    halt("EXIT was chosen on the title menu");
}

}  // namespace ps2::title_page
