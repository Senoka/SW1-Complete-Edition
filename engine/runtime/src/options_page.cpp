// Samurai Warriors Xtreme Legends: pages of ours in the game's own Options menu. GRAPHICS opens with four names, CAMERA, DETAIL, EFFECTS and
// SYSTEM, and SETTINGS has two more under the game's own rows, BATTLE and MAP AND SOUND. Each opens a page; triangle goes back, L1 and R1 go on to the next one.
//
// Options is the overlay opt1 at 0x6BB000. Its work area s (on the stack of 6BB080) holds
//   +00 the picture archive   +08, +0C, +10 a question or a note is open   +1C the fade, 0 to 42   +20 flags: 1 opening, 2 closing
//   +28 the page   +2C the next page   +30 the row of the first page
// and every frame 6BB1F0 calls the page's drawing routine (table 0x6C8D00) and, when no fade runs, its input routine (table 0x6C8D50).
// Pages 18 and 19 do not exist, but the tables have room for them. So nothing of the overlay's code is changed: four words of the
// tables point to small routines of ours (tools/graphics_code.py, options_section), which make system call 0xA0 and then call the
// routines of the list this file writes for them. Everything on the screen is drawn by the game's own routines:
//   268BB0 a picture   2681A0 the bar behind the chosen row   6C6C70 the line under a row   1CB640 a text   268950 the heading
//
// The words the game does not have are put together from the letters of the words it has, which are in its memory anyway; this file only
// knows where each letter stands. Q's tail, X, Y and Z are drawn here, because none of the menu's words has them.
#include "ps2/card_import.hpp"
#include "ps2/effects.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"
#include "ps2/between.hpp"
#include "ps2/video.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace ps2::options_page {
namespace {

using u32 = std::uint32_t;
using u8 = std::uint8_t;

constexpr u32 kCode = 0x06005A00u, kPoke = kCode + 0x40u, kFirstWord = 0x24050000u;  // four entries of 16 bytes, then "store a1 at a0"
constexpr u32 kDrawTable = 0x006C8D00u, kInputTable = 0x006C8D50u, kDrawMain = 0x006BFE80u, kInputMain = 0x006BB390u;
constexpr u32 kArt = 0x08A00000u, kArtEnd = 0x08AE0000u, kList = 0x08AE0000u, kText = 0x08AE8000u, kRow = 0x08AEFF00u;
constexpr u32 kPictures = 296;            // the archive of this menu
constexpr u32 kDrawSettings = 0x006C0170u, kInputSettings = 0x006BBD40u;  // the game's SETTINGS page
constexpr int kSettingsPage = 1, kPage = 18, kEffectsPage = 19, kMainRow = 6;  // our pages; our line on the first page

enum Kind { kMainDraw, kMainInput, kPageDraw, kPageInput };
enum Row { kView, kTroop, kFov, kCamera, kSoldiers, kSquad, kDetail, kShadowFar, kResolution, kFilter, kVSync, kUnlock, kCounter, kWide, kHud, kButtons, kRenderer, kExclusive, kDefault, kDone, kRows };
// Some pages have more rows than fit: kShown of them are shown, around the chosen one.
constexpr int kPresetRow = 0, kFirstEffect = 1, kEffectsDefault = kFirstEffect + effects::kCount, kShown = 9;
constexpr u32 kOnOurs = kRow + 0xCu, kImportRow = kRow + 0x14u, kImportTop = kRow + 0x18u;  // kOnOurs: which of our names on SETTINGS is the chosen one, from 1; 0 none
constexpr u32 kGroupAt = kRow - 0x100u, kReturn = kGroupAt + 0x8u, kCursors = kGroupAt + 0x10u;  // the groups of our two pages; the name on SETTINGS to go back to; of each group the chosen row and the first one shown

// The IMPORT page is page 18 too, when Options was opened by IMPORT on the title menu. Words the game's code knows as well (tools/graphics_code.py, import_section):
constexpr u32 kImport = 0x08AEFF20u, kBackFromImport = kImport + 4u, kCopied = kImport + 8u;  // kImport: 1 wanted, 2 open

// ---- the lettering
struct Seed {
    char letter;
    int picture, x, y, level;  // a point of the letter, and how light its body is at least (the palette goes from dark to light)
    int foot_end = 1000;       // where its foot ends when it runs into the next letter's (rows from 22 down)
};
constexpr Seed kLetters[] = {
    {'A', 108, 12, 8, 9}, {'C', 111, 49, 8, 9}, {'D', 108, 39, 8, 9},  {'E', 111, 60, 8, 9}, {'F', 9, 31, 8, 11}, {'G', 109, 26, 8, 9}, {'H', 3, 22, 9, 14},
    {'I', 108, 56, 8, 9}, {'L', 109, 94, 8, 9}, {'M', 109, 38, 8, 9},  {'N', 92, 89, 8, 9},  {'O', 111, 26, 8, 9}, {'P', 11, 44, 8, 11}, {'R', 12, 66, 8, 9},
    {'S', 139, 10, 8, 9}, {'T', 139, 52, 7, 9}, {'U', 109, 106, 8, 9}, {'V', 111, 6, 8, 9},  {'W', 92, 35, 8, 9}};
constexpr Seed kHeading[] = {{'G', 138, 164, 8, 14}, {'R', 84, 179, 8, 14}, {'A', 141, 35, 8, 14}, {'P', 221, 25, 8, 9},
                             {'H', 144, 31, 8, 15, 45}, {'I', 221, 78, 8, 9},  {'C', 144, 19, 8, 14}, {'S', 84, 18, 8, 14},
                             {'M', 16, 49, 8, 9},  {'O', 107, 35, 8, 15}, {'T', 107, 139, 7, 15}};

constexpr int kHeight = 40;
struct Picture {
    int width = 0, height = 0;
    std::vector<u8> index;
    u8 at(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height ? index[static_cast<std::size_t>(y * width + x)] : 0; }
};
struct Dot {
    int x, y;
    u8 v;
};
using Glyph = std::vector<Dot>;

u32 picture_at(u32 archive, int n) { return archive + ld32(archive + 4u + 4u * static_cast<u32>(n)); }

Picture read_picture(u32 archive, int n) {
    const u32 at = picture_at(archive, n) + 16u;
    Picture p;
    p.width = ld8(at + 20) | ld8(at + 21) << 8;
    p.height = ld8(at + 22) | ld8(at + 23) << 8;
    if (ld8(at + 19) != 4 || p.width > 640 || p.height > 448) return {};  // 16 colours, all of these
    const u32 dots = at + (ld32(at + 12) & 0xFFFFu);
    p.index.resize(static_cast<std::size_t>(p.width * p.height));
    for (int i = 0; i < p.width * p.height; ++i) p.index[static_cast<std::size_t>(i)] = ld8(dots + static_cast<u32>(i / 2)) >> (4 * (i & 1)) & 15;
    return p;
}

// The letter at the seed: its body (joined dots of at least `level`), and the softer dots at its edge that are nearer to it than to a neighbour.
Glyph cut_letter(const Picture &p, const Seed &s, int edge) {
    std::vector<int> owner(p.index.size(), 0);
    const auto cell = [&](int x, int y) -> int & { return owner[static_cast<std::size_t>(y * p.width + x)]; };
    constexpr int kSteps[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    if (p.at(s.x, s.y) < s.level) return {};
    std::vector<std::pair<int, int>> front, body{{s.x, s.y}};
    cell(s.x, s.y) = 1;
    for (std::size_t i = 0; i < body.size(); ++i)
        for (const auto &d : kSteps) {
            const int x = body[i].first + d[0], y = body[i].second + d[1];
            if (p.at(x, y) >= s.level && !cell(x, y)) {
                cell(x, y) = 1;
                body.emplace_back(x, y);
            }
        }
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x)
            if (p.at(x, y) >= s.level) {
                if (!cell(x, y)) cell(x, y) = 2;
                front.emplace_back(x, y);
            }
    for (int step = 0; step < 2; ++step) {
        std::vector<std::pair<int, int>> next;
        for (const auto &[fx, fy] : front)
            for (const auto &d : kSteps) {
                const int x = fx + d[0], y = fy + d[1];
                if (p.at(x, y) >= edge && !cell(x, y)) {
                    cell(x, y) = cell(fx, fy);
                    next.emplace_back(x, y);
                }
            }
        front = std::move(next);
    }
    Glyph g;
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x)
            if (cell(x, y) == 1 && (y < 22 || x <= s.foot_end)) g.push_back({x, y, p.at(x, y)});
    return g;
}

// Straight-sided shapes, 0 to 18 from the top to the foot of a letter, leaned like the others, with soft edges.
using Shape = std::array<std::array<float, 2>, 4>;
void draw_shapes(Glyph &g, const std::vector<Shape> &shapes, int left, int top) {
    for (int y = -2; y < 26; ++y)
        for (int x = -4; x < 26; ++x) {
            int in = 0;
            for (int k = 0; k < 16; ++k) {
                const float py = static_cast<float>(y) + (static_cast<float>(k / 4) + 0.5f) / 4.0f;
                const float px = static_cast<float>(x) + (static_cast<float>(k % 4) + 0.5f) / 4.0f - 0.2f * (18.0f - py);
                for (const Shape &s : shapes) {
                    bool inside = true;
                    for (std::size_t i = 0; i < 4 && inside; ++i) {
                        const auto &a = s[i], &b = s[(i + 1) % 4];
                        inside = (b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]) >= 0.0f;
                    }
                    if (inside) {
                        ++in;
                        break;
                    }
                }
            }
            if (in < 2) continue;
            const u8 v = static_cast<u8>(7 + (in + 1) / 2);
            const auto same = std::find_if(g.begin(), g.end(), [&](const Dot &d) { return d.x == x + left && d.y == y + top; });
            if (same == g.end()) g.push_back({x + left, y + top, v});
            else same->v = std::max(same->v, v);
        }
}

class Font {
public:
    Font(u32 archive, const Seed *seeds, std::size_t count, int edge) {
        for (std::size_t i = 0; i < count; ++i) glyphs_[static_cast<std::size_t>(seeds[i].letter - 'A')] = cut_letter(read_picture(archive, seeds[i].picture), seeds[i], edge);
        Glyph q = of('O');
        if (!q.empty()) {
            int left = 1000;
            for (const Dot &d : q) left = std::min(left, d.x);
            draw_shapes(q, {Shape{{{5.6f, 13.6f}, {8.0f, 13.2f}, {12.8f, 19.9f}, {10.0f, 19.9f}}}, Shape{{{11.6f, 18.4f}, {15.0f, 18.0f}, {14.2f, 19.9f}, {11.8f, 19.9f}}}}, left, 8);
        }
        glyphs_['Q' - 'A'] = std::move(q);
        // B: a P with the bowl once more, eight dots lower
        Glyph b = of('P');
        for (const Dot &d : of('P'))
            if (d.y < 18) b.push_back({d.x - 1, d.y + 8, d.v});
        glyphs_['B' - 'A'] = std::move(b);
        // K: an I with a thin arm and a strong leg
        Glyph k = of('I');
        if (!k.empty()) {
            int left = 1000;
            for (const Dot &d : k) left = std::min(left, d.x);
            draw_shapes(k, {Shape{{{10.6f, 0.8f}, {12.9f, 0.8f}, {5.4f, 11.4f}, {4.2f, 9.8f}}}, Shape{{{9.0f, 0.0f}, {14.4f, 0.0f}, {14.4f, 1.6f}, {9.0f, 1.6f}}},
                            Shape{{{6.0f, 8.4f}, {8.4f, 5.6f}, {14.2f, 17.2f}, {10.8f, 17.2f}}}, Shape{{{9.2f, 16.3f}, {15.6f, 16.3f}, {15.6f, 18.0f}, {9.2f, 18.0f}}}}, left, 8);
        }
        glyphs_['K' - 'A'] = std::move(k);
        draw_shapes(glyphs_['Z' - 'A'],
                    {Shape{{{0.6f, 0.0f}, {12.2f, 0.0f}, {12.2f, 2.1f}, {0.6f, 2.1f}}}, Shape{{{0.6f, 0.0f}, {2.2f, 0.0f}, {1.7f, 5.2f}, {0.3f, 5.2f}}},
                     Shape{{{8.6f, 1.2f}, {12.2f, 1.2f}, {3.9f, 16.8f}, {0.3f, 16.8f}}}, Shape{{{0.0f, 15.9f}, {12.0f, 15.9f}, {12.0f, 18.0f}, {0.0f, 18.0f}}},
                     Shape{{{10.9f, 12.4f}, {12.4f, 12.4f}, {12.2f, 18.0f}, {10.4f, 18.0f}}}},
                    0, 8);
        draw_shapes(glyphs_['X' - 'A'],
                    {Shape{{{1.2f, 0.6f}, {4.9f, 0.6f}, {13.0f, 17.4f}, {9.3f, 17.4f}}}, Shape{{{11.2f, 0.6f}, {12.9f, 0.6f}, {2.6f, 17.4f}, {0.9f, 17.4f}}},
                     Shape{{{-0.2f, 0.0f}, {6.4f, 0.0f}, {6.4f, 1.6f}, {-0.2f, 1.6f}}}, Shape{{{9.2f, 0.0f}, {14.4f, 0.0f}, {14.4f, 1.6f}, {9.2f, 1.6f}}},
                     Shape{{{-0.6f, 16.4f}, {4.6f, 16.4f}, {4.6f, 18.0f}, {-0.6f, 18.0f}}}, Shape{{{7.8f, 16.4f}, {14.4f, 16.4f}, {14.4f, 18.0f}, {7.8f, 18.0f}}}},
                    0, 8);
        draw_shapes(glyphs_['Y' - 'A'],
                    {Shape{{{0.8f, 0.6f}, {4.4f, 0.6f}, {8.6f, 9.6f}, {5.4f, 10.6f}}}, Shape{{{11.0f, 0.6f}, {12.7f, 0.6f}, {8.3f, 10.6f}, {6.7f, 9.6f}}},
                     Shape{{{5.4f, 9.0f}, {8.4f, 9.0f}, {8.4f, 17.0f}, {5.4f, 17.0f}}}, Shape{{{-0.6f, 0.0f}, {6.0f, 0.0f}, {6.0f, 1.6f}, {-0.6f, 1.6f}}},
                     Shape{{{9.0f, 0.0f}, {14.2f, 0.0f}, {14.2f, 1.6f}, {9.0f, 1.6f}}}, Shape{{{3.4f, 16.4f}, {10.4f, 16.4f}, {10.4f, 18.0f}, {3.4f, 18.0f}}}},
                    0, 8);
    }
    const Glyph &of(char c) const { return glyphs_[static_cast<std::size_t>(c - 'A')]; }

    // The bodies of a word's letters, `gap` dots apart where two letters come closest; `width` 0 when a letter is missing.
    Picture word(std::string_view text, int left, int gap, int width) const {
        Picture p;
        p.width = width;
        p.height = kHeight;
        p.index.assign(static_cast<std::size_t>(width * kHeight), 0);
        std::array<int, kHeight> right;
        right.fill(-1000);
        int extra = 0;
        bool first = true;
        for (const char c : text) {
            if (c == ' ') {
                extra = 7;
                continue;
            }
            const Glyph &g = of(c);
            if (g.empty()) return {};
            std::array<int, kHeight> start;
            start.fill(1000);
            int least = 1000;
            for (const Dot &d : g) {
                if (d.y >= 0 && d.y < kHeight) start[static_cast<std::size_t>(d.y)] = std::min(start[static_cast<std::size_t>(d.y)], d.x);
                least = std::min(least, d.x);
            }
            int shift = left - least;
            if (!first) {
                shift = -1000;
                for (int y = 0; y < kHeight; ++y)
                    for (int o = -2; o <= 2; ++o)
                        if (y + o >= 0 && y + o < kHeight && start[static_cast<std::size_t>(y)] < 1000 && right[static_cast<std::size_t>(y + o)] > -1000)
                            shift = std::max(shift, right[static_cast<std::size_t>(y + o)] + 1 + gap + extra - start[static_cast<std::size_t>(y)]);
            }
            for (const Dot &d : g) {
                const int x = d.x + shift;
                if (x < 0 || x >= width || d.y < 0 || d.y >= kHeight) continue;
                u8 &v = p.index[static_cast<std::size_t>(d.y * width + x)];
                v = std::max(v, d.v);
                right[static_cast<std::size_t>(d.y)] = std::max(right[static_cast<std::size_t>(d.y)], x);
            }
            first = false;
            extra = 0;
        }
        return p;
    }

private:
    std::array<Glyph, 26> glyphs_;
};

// The square of each dot's distance to the nearest dot of a letter, `down` dots further down.
std::vector<int> distances(const Picture &p, int body, int down) {
    constexpr int kFar = 100;
    std::vector<int> column(p.index.size(), kFar), out(p.index.size(), kFar * kFar);
    for (int x = 0; x < p.width; ++x)
        for (int y = 0; y < p.height; ++y)
            for (int o = 0; o < 14; ++o)
                if (p.at(x, y - down - o) >= body || p.at(x, y - down + o) >= body) {
                    column[static_cast<std::size_t>(y * p.width + x)] = o;
                    break;
                }
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x) {
            int best = kFar * kFar;
            for (int o = -14; o <= 14; ++o)
                if (x + o >= 0 && x + o < p.width) {
                    const int c = column[static_cast<std::size_t>(y * p.width + x + o)];
                    if (c < kFar) best = std::min(best, c * c + o * o);
                }
            out[static_cast<std::size_t>(y * p.width + x)] = best;
        }
    return out;
}

enum class Style { label, heading, chosen, other };
Picture finish(const Picture &word, Style style) {
    const int body = style == Style::heading ? 7 : 8;
    const std::vector<int> near = distances(word, body, 0), below = style == Style::label ? distances(word, body, 5) : near;
    // the shade for a distance of up to 1, 2, 3 ... dots
    static constexpr u8 kLabel[] = {7, 7, 7, 6}, kFall[] = {5, 5, 5, 5, 4, 4, 3, 3, 2, 2, 2, 1, 1}, kHead[] = {6, 6, 6, 5, 4, 3, 2, 1},
                        kGlow[] = {10, 9, 8, 7, 5, 4, 3, 2, 1}, kGrey[] = {9, 9, 8, 7, 6, 5, 4, 3, 2, 1};
    const auto shade = [](const auto &table, int square) -> u8 {
        const int step = std::max(0, static_cast<int>(std::ceil(std::sqrt(static_cast<float>(square)) - 0.4f)) - 1);
        return step < static_cast<int>(std::size(table)) ? table[step] : 0;
    };
    Picture out = word;
    for (std::size_t i = 0; i < word.index.size(); ++i) {
        const u8 v = word.index[i];
        if (v >= body) {
            if (style == Style::chosen || style == Style::other) out.index[i] = static_cast<u8>(10 + ((v - 7) * 5 + 4) / 8);
            continue;
        }
        switch (style) {
        case Style::label: out.index[i] = std::max(shade(kLabel, near[i]), shade(kFall, below[i])); break;
        case Style::heading: out.index[i] = shade(kHead, near[i]); break;
        case Style::chosen: out.index[i] = shade(kGlow, near[i]); break;
        case Style::other: out.index[i] = shade(kGrey, near[i]); break;
        }
    }
    return out;
}

// ---- the page's own archive, in the game's format
constexpr std::string_view kLabels[] = {"VIEW DISTANCE", "TROOP DISTANCE", "FIELD OF VIEW", "CAMERA HEIGHT", "SOLDIERS", "SQUAD SIZE", "TROOP DETAIL", "SHADOW REACH", "RESOLUTION", "TEXTURE FILTER", "V SYNC", "FPS UNLOCK", "FPS COUNTER", "WIDESCREEN", "HUD SIZE", "BUTTONS", "RENDERER", "EXCLUSIVE", "DEFAULT", "DONE", "GRAPHICS",
                                        // the second page, in the order of effects::Effect
                                        "PRESET", "SHADOWS", "LIGHTING", "METAL", "SKIN AND HAIR", "SUN HEIGHT", "SOFT SHADE", "SUN SHAFTS", "CLOUD SHADOWS", "GLOW", "DEPTH OF FIELD", "MIST", "WET GROUND", "WEATHER",
                                        "MOTION BLUR", "COLORS", "BRIGHTNESS", "ANTI ALIASING", "SHARPNESS", "VIGNETTE", "FILM GRAIN", "LENS FRINGE",
                                        // our rows that were on the SETTINGS page
                                        "SKIP CASTLES", "TURN LOCK", "CENTER CAMERA", "RIGHT STICK", "INVERT CAMERA", "HORSE CALL", "MASS BATTLES", "SOUNDS AT ONCE", "SOUND DISTANCE", "ALLY BARS", "CASTLE MAP", "TREASURE MAP", "KO MORALE",
                                        // the groups, in the order of Group
                                        "CAMERA", "DETAIL", "EFFECTS", "SYSTEM", "BATTLE", "MAP AND SOUND",
                                        // the IMPORT page
                                        "OTHER FILE"};
constexpr int kLabelPreset = kRows + 1, kLabelOurs = kLabelPreset + 1 + effects::kCount, kOurs = 13, kLabelGroups = kLabelOurs + kOurs, kLabelFile = kLabelGroups + 6;
static_assert(std::size(kLabels) == kLabelFile + 1);
constexpr std::string_view kWords[] = {"NORMAL", "LARGE", "HUGE", "MEDIUM", "SMALL", "OFF", "ON", "LOW", "HIGH", "ULTRA", "PETALS", "LEAVES", "DUST", "FIREFLIES", "RAIN", "SNOW",
                                       "VIVID", "WARM", "COLD", "FILM", "PAINTED", "MONO", "FXAA", "TAA", "AUTO", "PS", "XBOX", "SLOW", "FAST", "DIRECTX", "VULKAN", "STICK", "PAD"};
enum Word { kNormal, kLarge, kHuge, kMedium, kSmall, kOff, kOn, kLow, kHigh, kUltra, kPetals, kLeaves, kDust, kFireflies, kRain, kSnow, kVivid, kWarm, kCold, kFilm, kPainted, kMono, kFxaa, kTaa, kAuto, kPs, kXbox, kSlow, kFast, kDirectX, kVulkan, kStick, kDpad };
enum Art { kArtHeading, kArtLabels, kArtWords = kArtLabels + 2 * static_cast<int>(std::size(kLabels)), kArtBars = kArtWords + 2 * static_cast<int>(std::size(kWords)), kArtImport = kArtBars + 4, kArtCount };

std::vector<u8> g_archive;  // made once a run; the game's memory gets a copy
constexpr int kWordLeft = 10, kWordMiddle = 17;            // in a word's picture: where its first letter begins, and the middle of the letters
std::array<int, std::size(kWords)> g_word_width{};         // how wide its letters are together

void copy_from_game(std::vector<u8> &out, u32 at, u32 bytes) {
    for (u32 i = 0; i < bytes; ++i) out.push_back(ld8(at + i));
}

bool make_archive(u32 archive) {
    const Font font(archive, kLetters, std::size(kLetters), 8), heading(archive, kHeading, std::size(kHeading), 7);
    std::vector<std::vector<u8>> files;
    const auto add = [&](const Picture &p, int pattern, int colours_from, u32 colours_at) {
        // the head of a picture of the same size, our dots, and 16 colours of a picture of the kind we want (twice when the pattern has 32)
        const u32 head = picture_at(archive, pattern), of = picture_at(archive, colours_from) + 16u;
        const u32 colours = of + (ld32(of + 12) & 0xFFFFu) + ld32(of + 8) + colours_at;
        std::vector<u8> f;
        copy_from_game(f, head, 64);
        for (std::size_t i = 0; i < p.index.size(); i += 2) f.push_back(static_cast<u8>(p.index[i] | p.index[i + 1] << 4));
        for (u32 have = 0; have < ld32(head + 16u + 4u); have += 64) copy_from_game(f, colours, 64);
        files.push_back(std::move(f));
    };
    const Picture title = heading.word("GRAPHICS", 10, 2, 200);
    if (!title.width) return false;
    add(finish(title, Style::heading), 25, 25, 0);
    for (const std::string_view text : kLabels) {
        const Picture word = font.word(text, 6, 2, 224);
        if (!word.width) return false;
        const Picture done = finish(word, Style::label);
        add(done, 4, 26, 0);    // chosen
        add(done, 4, 26, 64);   // not chosen: the dark half of the labels' colours
    }
    std::size_t number = 0;
    for (const std::string_view text : kWords) {
        const Picture word = font.word(text, kWordLeft, 1, 136);
        if (!word.width) return false;
        int right = 0;
        for (int i = 0; i < word.width * word.height; ++i)
            if (word.index[static_cast<std::size_t>(i)]) right = std::max(right, i % word.width + 1);
        g_word_width[number++] = right - kWordLeft;
        add(finish(word, Style::chosen), 12, 36, 0);
        add(finish(word, Style::other), 12, 51, 0);
    }
    // The gauge's bars four at a time: the menu has room for only some 650 pieces of pictures a frame, and full gauges bar by bar took too many of them.
    constexpr int kBar = 0x78, kFour = 12;  // the first bar; a picture of the size we put four of them in
    const auto colours_of = [&](int n) {
        const u32 of = picture_at(archive, n) + 16u;
        return of + (ld32(of + 12) & 0xFFFFu) + ld32(of + 8);
    };
    for (int group = 0; group < 4; ++group) {
        Picture four;
        four.width = 136;
        four.height = kHeight;
        std::vector<u32> colours;
        const auto index_of = [&](u32 colour) {
            const auto it = std::find(colours.begin(), colours.end(), colour);
            if (it != colours.end()) return static_cast<u8>(it - colours.begin());
            if (colours.size() < 16) {
                colours.push_back(colour);
                return static_cast<u8>(colours.size() - 1);
            }
            int best = 0, least = 1 << 30;
            for (int i = 0; i < 16; ++i) {
                int far = 0;
                for (int b = 0; b < 32; b += 8) {
                    const int d = static_cast<int>(colours[static_cast<std::size_t>(i)] >> b & 255u) - static_cast<int>(colour >> b & 255u);
                    far += d * d;
                }
                if (far < least) least = far, best = i;
            }
            return static_cast<u8>(best);
        };
        four.index.assign(static_cast<std::size_t>(four.width * four.height), index_of(0));  // 0: nothing there
        for (int i = 0; i < 4; ++i) {
            const int n = kBar + 4 * group + i;
            const Picture bar = read_picture(archive, n);
            if (!bar.width || bar.height > kHeight) return false;
            for (int y = 0; y < bar.height; ++y)
                for (int x = 0; x < bar.width; ++x) {
                    const u32 colour = ld32(colours_of(n) + 4u * bar.at(x, y));
                    if (colour >> 24) four.index[static_cast<std::size_t>(y * four.width + 16 * i + x)] = index_of(colour);
                }
        }
        add(four, kFour, kFour, 0);
        colours.resize(16, 0);
        std::vector<u8> &f = files.back();
        for (std::size_t at = 64 + four.index.size() / 2, i = 0; at + 4 <= f.size(); at += 4, ++i) std::memcpy(f.data() + at, &colours[i % 16], 4);
    }
    const Picture import = heading.word("IMPORT", 10, 2, 200);
    if (!import.width) return false;
    add(finish(import, Style::heading), 25, 25, 0);
    std::vector<u8> out((4 + 4 * files.size() + 15) & ~std::size_t{15}, 0);
    const auto put = [&out](std::size_t at, u32 v) { std::memcpy(out.data() + at, &v, 4); };
    put(0, static_cast<u32>(files.size()));
    for (std::size_t i = 0; i < files.size(); ++i) {
        put(4 + 4 * i, static_cast<u32>(out.size()));
        out.insert(out.end(), files[i].begin(), files[i].end());
        out.resize((out.size() + 15) & ~std::size_t{15}, 0);
    }
    if (std::getenv("PS2_FX_LOG")) for (std::size_t i = 0; i < std::size(kWords); ++i) std::fprintf(stderr, "%s %d%s", kWords[i].data(), g_word_width[i], i + 1 < std::size(kWords) ? ", " : "\n");
    if (std::getenv("PS2_FX_LOG")) std::fprintf(stderr, "[options] lettering: %zu of %u bytes\n", out.size(), kArtEnd - kArt);
    if (out.size() > kArtEnd - kArt) return false;
    g_archive = std::move(out);
    return true;
}

bool art_ready(u32 archive) {
    if (ld32(kArt) == kArtCount && !g_archive.empty()) return true;
    if (g_archive.empty()) {
        static bool failed = false;
        if (failed || ld32(archive) != kPictures) return false;
        if (!make_archive(archive)) {
            failed = true;
            std::fprintf(stderr, "[options] the menu's lettering is not as expected: no GRAPHICS page\n");
            return false;
        }
    }
    for (std::size_t i = 0; i < g_archive.size(); i += 4) {
        u32 v = 0;
        std::memcpy(&v, g_archive.data() + i, 4);
        st32(kArt + static_cast<u32>(i), v);
    }
    return true;
}

// ---- the list of calls for the small routine: 16 words each (routine, a0 to a3, t0 to t3, four on the stack)
class List {
public:
    void call(u32 routine, std::initializer_list<int> arguments) {
        const u32 at = kList + 64u * count_++;
        for (u32 i = 0; i < 16; ++i) st32(at + 4 * i, 0);
        st32(at, routine);
        u32 i = 1;
        for (const int a : arguments) st32(at + 4 * i++, static_cast<u32>(a));
    }
    u32 end() {
        st32(kList + 64u * count_, 0);
        return kList;
    }
    void picture(u32 archive, int n, int x, int y, int alpha, int light = 128) { call(0x00268BB0u, {static_cast<int>(archive), n, 3, light, light, light, alpha, x, y, 0, -1, -1}); }
    void picture_sized(u32 archive, int n, int x, int y, int width, int height, int alpha) { call(0x00268BB0u, {static_cast<int>(archive), n, 3, 128, 128, 128, alpha, x, y, 0, width, height}); }
    void line(int y, int alpha) { call(0x006C6C70u, {16, y, 64, 480, alpha}); }
    void bar(int x, int y, int row, bool chosen) { call(0x002681A0u, {x, y, 3, row, chosen, 0}); }
    void bar_colour(int colour) { call(0x00268160u, {colour, 0}); }
    void sound(int which) { call(0x001CDB50u, {which, 0, 0x2CDC, 0x2CDC, 0x1000}); }  // 0 move, 1 choose, 2 back
    void poke(u32 at, u32 value) { call(kPoke, {static_cast<int>(at), static_cast<int>(value)}); }

private:
    u32 count_ = 0;
};

// ---- the settings
constexpr int kLevels = 16;
constexpr int kOnScreen[kLevels] = {24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 208, 224};
constexpr int distance(int level) { return 100 + 20 * level; }
int distance_level(int percent) { return std::clamp((percent - 100 + 10) / 20, 0, kLevels - 1); }
int on_screen_level(int n) {
    int level = 0;
    while (level + 1 < kLevels && kOnScreen[level + 1] <= n) ++level;
    return level;
}
int fov_level(int degrees) { return std::clamp((degrees - 30) / 2, 0, kLevels - 1); }      // 30 to 60 degrees from top to bottom
int height_level(int degrees) { return std::clamp(degrees / 3, 0, kLevels - 1); }          // 0 to 45 degrees
int hud_choice() { return hud_size() >= 88 ? 0 : hud_size() >= 63 ? 1 : 2; }
int scale() { return std::clamp(static_cast<int>(video_scale()), 1, 4); }

constexpr int kUnlocks[] = {0, 120, 180, 1};  // off, low, medium, high: as many as the screen shows
int unlock_choice(const GraphicsSettings &s) { return s.fps_unlock == 120 ? 1 : s.fps_unlock == 180 ? 2 : s.fps_unlock ? 3 : 0; }

bool change(int row, int step) {
    GraphicsSettings s = graphics_settings();
    const auto move = [step](int now, int last) { return std::clamp(now + step, 0, last); };
    switch (row) {
    case kView: {
        const int now = distance_level(s.view_distance), next = move(now, kLevels - 1);
        if (next == now) return false;
        s.view_distance = distance(next);
        break;
    }
    case kTroop: {
        const int now = distance_level(s.soldier_distance), next = move(now, kLevels - 1);
        if (next == now) return false;
        s.soldier_distance = distance(next);
        break;
    }
    case kFov: {
        const int now = fov_level(s.field_of_view), next = move(now, kLevels - 1);
        if (next == now) return false;
        s.field_of_view = 30 + 2 * next;
        break;
    }
    case kCamera: {
        const int now = height_level(s.camera_height), next = move(now, kLevels - 1);
        if (next == now) return false;
        s.camera_height = 3 * next;
        break;
    }
    case kSoldiers: {
        const int now = on_screen_level(s.on_screen), next = move(now, kLevels - 1);
        if (next == now) return false;
        s.on_screen = kOnScreen[next];
        break;
    }
    case kSquad: {
        const int now = s.squad_size / 10, next = move(now, 2);
        if (next == now) return false;
        s.squad_size = 10 * next;
        break;
    }
    case kDetail: {
        const int next = move(s.soldier_detail, 3);
        if (next == s.soldier_detail) return false;
        s.soldier_detail = next;
        break;
    }
    case kResolution: {
        const int next = move(scale() - 1, 3) + 1;
        if (next == scale()) return false;
        set_video_scale(static_cast<u32>(next));
        return true;
    }
    case kVSync: {
        const int next = move(s.v_sync, 1);
        if (next == s.v_sync) return false;
        s.v_sync = next;
        break;
    }
    case kUnlock: {
        const int now = unlock_choice(s), next = move(now, 3);
        if (next == now) return false;
        s.fps_unlock = kUnlocks[next];
        break;
    }
    case kCounter: {
        const int next = move(s.fps_counter, 1);
        if (next == s.fps_counter) return false;
        s.fps_counter = next;
        break;
    }
    case kShadowFar: {
        const int next = move(s.shadow_distance, 2);
        if (next == s.shadow_distance) return false;
        s.shadow_distance = next;
        break;
    }
    case kFilter: {
        const int next = move(s.texture_filter, 4);
        if (next == s.texture_filter) return false;
        s.texture_filter = next;
        break;
    }
    case kExclusive: {
        const int next = move(s.exclusive, 1);
        if (next == s.exclusive) return false;
        s.exclusive = next;
        break;
    }
    case kRenderer: {
        const int next = move(s.renderer, 1);
        if (next == s.renderer) return false;
        s.renderer = next;
        break;
    }
    case kButtons: {
        const int next = move(s.buttons, 2);
        if (next == s.buttons) return false;
        s.buttons = next;
        break;
    }
    case kWide: {
        const bool on = step < 0;  // ON stands on the left
        if (g_options.widescreen_built || on == widescreen_wanted()) return false;
        set_widescreen(on);
        return true;
    }
    case kHud: {
        const int next = move(hud_choice(), 2);
        if (!has_hud_size() || next == hud_choice()) return false;
        set_hud_size(100 - 25 * next);
        return true;
    }
    default: return false;
    }
    set_graphics_settings(s);
    return true;
}

std::string text_of(int row) {
    const GraphicsSettings s = graphics_settings();
    char b[160] = "";
    switch (row) {
    case kView:
        if (s.view_distance == 100) return "How far you see. Now as in the original game.";
        std::snprintf(b, sizeof b, "How far you see. Now %d%% of the original game.", s.view_distance);
        break;
    case kTroop:
        if (s.soldier_distance == 100) return "How far away soldiers appear. Now as in the original game.";
        // (they end where the scenery ends at the latest: apply_graphics)
        std::snprintf(b, sizeof b, s.soldier_distance > s.view_distance ? "How far away soldiers appear, up to VIEW DISTANCE. Now %d%%." : "How far away soldiers appear. Now %d%% of the original game.", s.soldier_distance);
        break;
    case kFov: {
        if (s.field_of_view == 30) return "How wide you see. Now as in the original game.";
        const double half = std::tan(s.field_of_view * 3.14159265 / 360.0) * 320.0 / (widescreen_wanted() ? 168.0 : 224.0);
        std::snprintf(b, sizeof b, "How wide you see. Now %d degrees from side to side.", static_cast<int>(std::lround(2.0 * std::atan(half) * 180.0 / 3.14159265)));
        break;
    }
    case kCamera: return s.camera_height ? "The camera looks down from higher up." : "How high the camera is. Now as in the original game.";
    case kSoldiers:
        std::snprintf(b, sizeof b, s.on_screen > 128 ? "Up to %d soldiers on screen. More of them join the battle." : "Up to %d soldiers on screen.", s.on_screen);
        break;
    case kSquad:
        if (!s.squad_size) return "Soldiers in each squad, as in the original game.";
        std::snprintf(b, sizeof b, "%d soldiers in each squad, from the next battle on.", s.squad_size);
        break;
    case kDetail:
        return s.soldier_detail ? "Soldiers far away are drawn simpler. Low is the fastest." : "Far soldiers in full while the PC keeps up.";
    case kResolution: {
        return scale() == 1 ? "What the game draws, across x down. Now as on PlayStation 2." : "What the game draws, across x down, before it fills your screen.";
    }
    case kVSync: return s.v_sync ? "Pictures wait for the screen. No torn pictures." : "Pictures do not wait. Quicker, but they can tear.";
    case kUnlock: {
        const int most = between::most(s.v_sync != 0);
        if (most <= 60) return "Your screen shows 60 a second. More only without V SYNC.";
        if (!s.fps_unlock) std::snprintf(b, sizeof b, "The game's own 60 pictures a second. High: up to %d.", most);
        else std::snprintf(b, sizeof b, "Up to %d pictures a second, at the game's own speed.", most);
        break;
    }
    case kCounter: return "The pictures you really get a second. In battle also the game's speed.";
    case kShadowFar: return effects::get()[effects::kShadows] ? "How far away shadows are drawn." : "How far shadows reach. Needs SHADOWS on the next page.";
    case kFilter: return "Clear ground in the distance. Off as in the original game.";
    case kExclusive: return "Full screen (F11) sets the monitor for the game. From the next F11.";
    case kRenderer: return "How Windows draws, from the next start. Try it if DirectX fails.";
    case kButtons: return s.buttons == 1 ? "Shows the buttons of a PlayStation controller." : s.buttons == 2 ? "Shows the buttons of an Xbox controller." : "Shows the buttons of the controller you use.";
    case kWide: return widescreen_wanted() ? "Widescreen picture, 16:9." : "Original picture, 4:3.";
    case kHud: return widescreen_wanted() ? "Size of the gauges and the map in battle." : "Size of the gauges and the map. Needs widescreen.";
    default: return "";
    }
    return b;
}

// ---- drawing and input
int shown_y(int i) { return 78 + 31 * i; }
int top_of(u32 at, int rows) { return std::clamp(static_cast<int>(ld32(at)), 0, std::max(0, rows - kShown)); }
// The rows from `top` on are shown; the ones before and after the chosen one stay in sight.
void show_row(u32 at, int row, int rows) { st32(at, static_cast<u32>(std::clamp(std::clamp(top_of(at, rows), row + 2 - kShown, row - 1), 0, std::max(0, rows - kShown)))); }

struct Fade {
    int all, label, start;  // brightness of the values and of the labels (0 to 128), and where the first label stands before it is stopped at x 30
    bool settled;           // this page stays: the bar is shown
};
Fade fade_of(u32 s, int start) {
    const int count = static_cast<int>(ld32(s + 0x1Cu));
    const bool closing = ld32(s + 0x20u) & 2u;
    const int all = count * 128 / 42;
    return {all, closing ? all : 128, closing ? start : start - (42 - count) * 640 / 42, !(ld32(s + 0x20u) & 1u) && ld32(s + 0x28u) == ld32(s + 0x2Cu)};
}

int label_picture(int which, bool chosen) { return kArtLabels + 2 * which + !chosen; }

// ---- the second page
using Choices = std::vector<Word>;
const Choices &choices_of(int row) {
    static const Choices kAmount[] = {{kOff, kOn}, {kOff, kLow, kHigh}, {kOff, kLow, kMedium, kHigh}, {kOff, kLow, kMedium, kHigh, kUltra}};
    static const Choices kSunHeights{kHigh, kMedium, kLow}, kWeathers{kOff, kPetals, kLeaves, kDust, kFireflies, kRain, kSnow}, kLooks{kNormal, kVivid, kWarm, kCold, kFilm, kPainted, kMono},
        kBright{kNormal, kLow, kMedium, kHigh, kUltra}, kSmooth{kOff, kFxaa, kTaa};
    if (row == kPresetRow) return kAmount[3];
    switch (row - kFirstEffect) {
    case effects::kSun: return kSunHeights;
    case effects::kWeather: return kWeathers;
    case effects::kColours: return kLooks;
    case effects::kGamma: return kBright;
    case effects::kEdges: return kSmooth;
    default: return kAmount[effects::kRows[row - kFirstEffect].last - 1];
    }
}
int choice_of(int row, const effects::Values &now) { return row == kPresetRow ? effects::preset_of(now) : now[static_cast<std::size_t>(row - kFirstEffect)]; }

bool change_effect(int row, int step) {
    if (row > effects::kCount) return false;
    effects::Values now = effects::get();
    const int was = choice_of(row, now), next = std::clamp(was < 0 ? (step > 0 ? 1 : 0) : was + step, 0, static_cast<int>(choices_of(row).size()) - 1);
    if (next == was) return false;
    if (row == kPresetRow) {
        for (std::size_t i = 0; i < effects::kCount; ++i)
            if (effects::in_preset(static_cast<int>(i))) now[i] = effects::kPreset[next][i];
    } else {
        now[static_cast<std::size_t>(row - kFirstEffect)] = next;
    }
    effects::set(now);
    return true;
}

std::string text_of_effect(int row) {
    static const char *const kTexts[] = {"Real shadows of people, trees and walls.", "Sunlight that shapes people and ground.", "Armor and weapons shine like real metal.", "Light sinks into skin and glides along hair.", "Where the sun stands. Low makes long shadows.",
                                         "Soft shade in corners and under feet.", "Beams of light from the sun.", "Shadows of clouds drift over the land.", "Bright things shine: sparks, fire, blades.",
                                         "What is far away gets soft, as in a film.", "Mist in the distance and over low ground.", "In the rain, wet ground mirrors the battle.",
                                         "Petals, leaves, dust, fireflies, rain or snow.", "Fast camera turns get smooth.", "The mood: vivid, warm, cold, film, painted, mono.",
                                         "Makes dark battlefields easier to see.", "Smooth edges. TAA is finer.", "Brings out the detail of the picture.", "The corners of the picture get darker.",
                                         "Fine grain, as on film.", "Slight color edges, as from a lens."};
    static_assert(std::size(kTexts) == effects::kCount);
    if (row == kPresetRow) {
        const int now = effects::preset_of(effects::get());
        return now < 0 ? "Your own mix. A preset sets the effects together." : now == 0 ? "All effects at once. Off is the original look." : "All effects at once. Seen in battle.";
    }
    return kTexts[row - kFirstEffect];
}

u32 draw_main(u32 s) {
    List list;
    list.call(kDrawMain, {static_cast<int>(s)});
    if (art_ready(ld32(s))) {
        const Fade f = fade_of(s, 0x19E);
        const bool chosen = ld32(s + 0x30u) == kMainRow;
        constexpr int kY = 84 + 36 * kMainRow;
        if (f.settled) list.bar(-0xA2, kY, kMainRow, chosen);
        list.picture(kArt, label_picture(kRows, chosen), std::min(30, f.start - 64 * kMainRow), kY, f.label);
    }
    return list.end();
}

// The explanation under the rows and the page's number at the top, in the game's letters for texts; their brightness and size are put back afterwards.
void explain(List &list, const std::string &text, const char *turn, int light_now) {
    constexpr u32 kTextLight = 0x0052FA30u, kTextWide = 0x0052FA14u, kTextHigh = 0x0052FA18u;
    const u32 light = ld32(kTextLight), wide = ld32(kTextWide), high = ld32(kTextHigh);
    list.poke(kTextLight, static_cast<u32>(light_now) * 0x01010101u);
    list.poke(kTextWide, 12);
    list.poke(kTextHigh, 20);
    u32 at = kText + 0x4000u;  // (Texts writes from kText on)
    const auto write = [&](const std::string &words, int x, int y) {
        for (std::size_t i = 0; i <= words.size(); ++i) st8(at + static_cast<u32>(i), i < words.size() ? static_cast<u8>(words[i]) : 0);
        list.call(0x001CB640u, {static_cast<int>(at), x, y, 3});
        at += 256u;
    };
    write(text, 0x28, 0x172);
    if (turn) write(turn, 0x186, 0x1E);
    list.poke(kTextLight, light);
    list.poke(kTextWide, wide);
    list.poke(kTextHigh, high);
}

void draw_choices(List &list, const Choices &choices, int at, int y, int alpha);

// All choices of a row side by side, smaller than the words of the other pages: one size for the rows, less for a row that needs it (seven choices).
void draw_choices(List &list, const Choices &choices, int at, int y, int alpha) {
    constexpr float kFrom = 0xF8, kTo = 0x272, kSize = 0.78f;
    const auto width = [](Word w) { return static_cast<float>(g_word_width[w]); };
    const int gaps = std::max(1, static_cast<int>(choices.size()) - 1);
    float all = 0;
    for (const Word w : choices) all += width(w);
    const float least = gaps > 4 ? 9.0f : 15.0f, size = std::min(kSize, (kTo - kFrom - least * static_cast<float>(gaps)) / all);
    const float gap = std::min(gaps > 4 ? 30.0f : 21.0f, (kTo - kFrom - size * all) / static_cast<float>(gaps));
    float x = kFrom;
    for (std::size_t k = 0; k < choices.size(); ++k) {
        const Word w = choices[k];
        list.picture_sized(kArt, kArtWords + 2 * w + (static_cast<int>(k) != at), static_cast<int>(std::lround(x - size * kWordLeft)), y + static_cast<int>(std::lround(kWordMiddle * (1.0f - size))),
                           static_cast<int>(std::lround(136 * size)), static_cast<int>(std::lround(kHeight * size)), alpha);
        x += size * width(w) + gap;
    }
}

// Texts in the game's letters, of any size and light; at the end what the game had is put back.
class Texts {
public:
    explicit Texts(List &list) : list_(list), light_(ld32(kLight)), wide_(ld32(kWide)), high_(ld32(kHigh)) {}
    void write(const std::string &words, int x, int y, int bright, int alpha, int wide, int high) {
        if (words.empty()) return;
        list_.poke(kLight, static_cast<u32>(alpha) << 24 | static_cast<u32>(bright * alpha / 128) * 0x010101u);
        list_.poke(kWide, static_cast<u32>(wide));
        list_.poke(kHigh, static_cast<u32>(high));
        const std::size_t length = std::min<std::size_t>(words.size(), 127);
        for (std::size_t i = 0; i <= length; ++i) st8(at_ + static_cast<u32>(i), i < length ? static_cast<u8>(words[i]) : 0);
        list_.call(0x001CB640u, {static_cast<int>(at_), x, y, 3});
        at_ += 128u;
    }
    void end() {
        list_.poke(kLight, light_);
        list_.poke(kWide, wide_);
        list_.poke(kHigh, high_);
    }

private:
    static constexpr u32 kLight = 0x0052FA30u, kWide = 0x0052FA14u, kHigh = 0x0052FA18u;
    List &list_;
    u32 light_, wide_, high_, at_ = kText;
};

// ---- our settings that are no GRAPHICS rows of old, in the order of their labels
int GraphicsSettings::*const kOurSettings[kOurs] = {&GraphicsSettings::skip_castles, &GraphicsSettings::turn_lock, &GraphicsSettings::center_camera, &GraphicsSettings::right_stick, &GraphicsSettings::invert_camera, &GraphicsSettings::horse_call, &GraphicsSettings::mass_battles, &GraphicsSettings::sounds_at_once, &GraphicsSettings::sound_distance, &GraphicsSettings::ally_bars, &GraphicsSettings::castle_map, &GraphicsSettings::treasure_map, &GraphicsSettings::ko_morale};
enum Ours { kSkip, kLock, kCenter, kStickCamera, kInvert, kHorse, kMass, kSounds, kHearing, kAllyBars, kCastleMap, kTreasureMap, kMorale };
constexpr int kOurFirst[kOurs] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1};  // their first choice
constexpr int kOurLast[kOurs] = {1, 1, 1, 3, 1, 2, 1, 3, 4, 1, 1, 1, 6};  // their last choice
constexpr const char *kOurTexts[kOurs][3] = {{"Stages go on inside the castle, as in the original game.", "A stage is won once its battlefield is. No castle after it."},
                                             {"Your attacks go where you point the stick.", "Attacks keep their direction, as in the original game."},
                                             {"L1 centers only while you stand, as in the original.", "L1 turns the camera behind you, whatever you do."},
                                             {"The right stick does nothing, as in the original game.", "The right stick moves the camera around you."},
                                             {"Push the right stick up to look up.", "Push the right stick up to look down."},
                                             {"No calling, as in the original game.", "L3 calls your horse. Hold it to get on.", "Up on the D-pad calls your horse. Hold it to get on."},
                                             {"At most 8 squads crowd into one place, as in the original.", "Any number of squads may join the same fight."},
                                             {"New sounds cut off older ones, as in the original.", "In big fights sounds no longer cut each other off."},
                                             {"How far away you hear a battle, as in the original.", "You hear a battle from farther away. From the next battle on."},
                                             {"Only enemies and officers have life bars, as in the original.", "Your own soldiers have life bars too."},
                                             {"The castle map shows the rooms you have been to.", "The castle map shows every room from the start."},
                                             {"The castle map does not show chests and traps.", "Chests are on the castle map, and the traps of rooms it shows."},
                                             {"Every 50 KOs raise your army's morale, as in the original.", "Every 50 KOs raise your army's morale %d times as much.", "Every 50 KOs fill your army's morale."}};
std::string text_of_ours(int n) {
    const int value = graphics_settings().*kOurSettings[n];
    std::string text;
    if (n == kMorale) {
        char b[160];
        std::snprintf(b, sizeof b, kOurTexts[n][value <= 1 ? 0 : value == kOurLast[n] ? 2 : 1], value);
        text = b;
    } else {
        text = kOurTexts[n][n == kHorse ? value : value != kOurFirst[n]];
    }
    if (const std::size_t at = text.find("L1"); at != std::string::npos && effects::xbox_buttons()) text.replace(at, 2, "LB");
    if (const std::size_t at = text.find("L3"); at != std::string::npos && effects::xbox_buttons()) text.replace(at, 2, "LS");
    return text;
}

// ---- the groups. GRAPHICS opens with the names of its four, and SETTINGS has the names of two more under the game's own rows. Each group is a page.
enum Group { kNames, kCameraGroup, kDetailGroup, kEffectsGroup, kSystemGroup, kBattleGroup, kMapGroup, kGroups };
struct Item {
    enum What { row, effect, ours, open, standard, done } what;
    int n = 0;
};
const std::vector<Item> &items_of(int group) {
    static const std::vector<Item> kItems[kGroups] = {
        {{Item::open, kCameraGroup}, {Item::open, kDetailGroup}, {Item::open, kEffectsGroup}, {Item::open, kSystemGroup}, {Item::done}},
        {{Item::row, kFov}, {Item::row, kCamera}, {Item::ours, kStickCamera}, {Item::ours, kInvert}, {Item::ours, kCenter}, {Item::standard}, {Item::done}},
        {{Item::row, kView}, {Item::row, kTroop}, {Item::row, kSoldiers}, {Item::row, kSquad}, {Item::row, kDetail}, {Item::row, kShadowFar}, {Item::row, kFilter}, {Item::standard}, {Item::done}},
        [] {
            std::vector<Item> all;
            for (int i = kPresetRow; i < kEffectsDefault; ++i) all.push_back({Item::effect, i});
            all.push_back({Item::standard}), all.push_back({Item::done});
            return all;
        }(),
        {{Item::row, kResolution}, {Item::row, kWide}, {Item::row, kHud}, {Item::row, kExclusive}, {Item::row, kVSync}, {Item::row, kUnlock}, {Item::row, kCounter}, {Item::row, kRenderer}, {Item::row, kButtons}, {Item::done}},
        {{Item::ours, kLock}, {Item::ours, kHorse}, {Item::ours, kMass}, {Item::ours, kMorale}, {Item::ours, kAllyBars}, {Item::ours, kSkip}, {Item::done}},
        {{Item::ours, kCastleMap}, {Item::ours, kTreasureMap}, {Item::ours, kSounds}, {Item::ours, kHearing}, {Item::done}}};
    return kItems[std::clamp(group, 0, static_cast<int>(kGroups) - 1)];
}
constexpr const char *kGroupNames[kGroups] = {"", "Camera", "Detail", "Effects", "System", "Battle", "Map and sound"};
constexpr const char *kGroupTexts[kGroups] = {"", "How you see the battle, and what turns the camera.", "How far you see, how many soldiers, how finely drawn.", "Shadows, light, weather, colors and more.",
                                              "Resolution, screen, frame rate and buttons.", "Your attacks, your horse, soldiers and morale.", "What the castle map shows, and the sounds of a battle."};
constexpr int kFirstSettingsGroup = kBattleGroup, kSettingsGroups = 2;
bool of_settings(int group) { return group >= kFirstSettingsGroup; }

// Our two pages take turns, so that one can fade out while the other waits: each has the number of its group.
int group_at(u32 page) { return std::clamp(static_cast<int>(ld32(kGroupAt + 4u * (page == static_cast<u32>(kEffectsPage)))), 0, static_cast<int>(kGroups) - 1); }
u32 cursor_at(int group) { return kCursors + 8u * static_cast<u32>(group); }
int cursor_of(int group) { return std::clamp(static_cast<int>(ld32(cursor_at(group))), 0, static_cast<int>(items_of(group).size()) - 1); }

int label_of(const Item &i) {
    switch (i.what) {
    case Item::row: return i.n;
    case Item::effect: return kLabelPreset + i.n;
    case Item::ours: return kLabelOurs + i.n;
    case Item::open: return kLabelGroups + i.n - 1;
    case Item::standard: return kDefault;
    default: return kDone;
    }
}
std::string text_of(const Item &i, int group) {
    switch (i.what) {
    case Item::row: return text_of(i.n);
    case Item::effect: return text_of_effect(i.n);
    case Item::ours: return text_of_ours(i.n);
    case Item::open: return kGroupTexts[i.n];
    case Item::standard: return group == kEffectsGroup ? "All effects off, the original look." : "This page as at first.";
    default: return of_settings(group) ? "Back to the settings." : group == kNames ? "Back to the options." : "Back to the graphics settings.";
    }
}

// The choices of KO MORALE. The menu's own lettering has no numbers, the letters of the game's texts do.
void draw_times(Texts &texts, int at, int y, int alpha) {
    static constexpr const char *kTimes[] = {"1x", "2x", "3x", "4x", "5x", "Max"};
    for (int i = 0; i < 6; ++i) texts.write(i == at ? std::string("\x1b" "C2") + kTimes[i] + "\x1b" "R" : std::string(kTimes[i]), 0xFC + 58 * i, y + 7, i == at ? 128 : 60, alpha, 14, 22);  // (C2: the green of the game's texts)
}

// RESOLUTION: what is really drawn. The game draws 224 rows (its menus too: they end up in a picture of 224) and shows each of them twice.
void draw_sizes(Texts &texts, int at, int y, int alpha) {
    static constexpr const char *kSizes[] = {"640x224", "1280x448", "1920x672", "2560x896"};
    for (int i = 0; i < 4; ++i) texts.write(i == at ? std::string("\x1b" "C2") + kSizes[i] + "\x1b" "R" : std::string(kSizes[i]), 0xFC + 88 * i - (i ? 4 : 0), y + 7, i == at ? 128 : 60, alpha, 12, 22);
}

void draw_values(List &list, Texts &texts, u32 archive, const Item &item, int y, int alpha) {
    const GraphicsSettings now = graphics_settings();
    const auto slider = [&](int level) {
        list.picture(archive, 0x89, 0x100, y + 10, alpha);  // MIN
        list.picture(archive, 0x88, 0x22C, y + 10, alpha);  // MAX
        list.picture(archive, 0x77, 0x12A, y + 4, alpha);
        for (int i = 0; i <= level;) {
            const bool four = i % 4 == 0 && i + 3 <= level;
            list.picture(four ? kArt : archive, four ? kArtBars + i / 4 : 0x78 + i, 0x12A + 16 * i, y + 4, alpha);
            i += four ? 4 : 1;
        }
    };
    const auto words = [&](std::initializer_list<std::pair<Word, int>> choices, int which) {
        int i = 0;
        for (const auto &[word, x] : choices) list.picture(kArt, kArtWords + 2 * word + (i++ != which), x, y, alpha);
    };
    const auto choices = [&](const Choices &all, int which) { draw_choices(list, all, which, y, alpha); };
    const auto off_on = [&](int on) { words({{kOff, 0x11C}, {kOn, 0x186}}, on); };
    if (item.what == Item::effect) return choices(choices_of(item.n), choice_of(item.n, effects::get()));
    if (item.what == Item::ours) {
        const int value = now.*kOurSettings[item.n];
        switch (item.n) {
        case kMorale: return draw_times(texts, value - 1, y, alpha);
        case kHorse: return choices({kOff, kStick, kDpad}, value);
        case kSounds: return choices({kNormal, kMedium, kHigh, kUltra}, value);
        case kHearing: return choices({kNormal, kMedium, kHigh, kUltra}, value - 1);
        case kStickCamera: return choices({kOff, kSlow, kNormal, kFast}, value);
        default: return off_on(value != 0);
        }
    }
    if (item.what != Item::row) return;
    switch (item.n) {
    case kView: slider(distance_level(now.view_distance)); break;
    case kTroop: slider(distance_level(now.soldier_distance)); break;
    case kFov: slider(fov_level(now.field_of_view)); break;
    case kCamera: slider(height_level(now.camera_height)); break;
    case kSoldiers: slider(on_screen_level(now.on_screen)); break;
    case kSquad: words({{kNormal, 0x11C}, {kLarge, 0x18E}, {kHuge, 0x1F2}}, now.squad_size / 10); break;
    case kDetail: choices({kUltra, kHigh, kMedium, kLow}, now.soldier_detail); break;
    case kResolution: draw_sizes(texts, scale() - 1, y, alpha); break;
    case kWide:
        list.picture(archive, widescreen_wanted() ? 0x24 : 0x33, 0x12C, y - 2, alpha);
        list.picture(archive, widescreen_wanted() ? 0x34 : 0x25, 0x1AC, y - 2, alpha);
        break;
    case kVSync: off_on(now.v_sync); break;
    case kUnlock: choices({kOff, kLow, kMedium, kHigh}, unlock_choice(now)); break;
    case kCounter: off_on(now.fps_counter); break;
    case kShadowFar: words({{kNormal, 0x11C}, {kLarge, 0x18E}, {kHuge, 0x1F2}}, now.shadow_distance); break;
    case kFilter: choices({kOff, kLow, kMedium, kHigh, kUltra}, now.texture_filter); break;
    case kExclusive: off_on(now.exclusive); break;
    case kRenderer: words({{kDirectX, 0x11C}, {kVulkan, 0x1B6}}, now.renderer); break;
    case kButtons: words({{kAuto, 0x11C}, {kPs, 0x18E}, {kXbox, 0x1F2}}, now.buttons); break;
    case kHud: words({{kLarge, 0x11C}, {kMedium, 0x17E}, {kSmall, 0x1F2}}, hud_choice()); break;
    default: break;
    }
}

u32 draw_group(u32 s) {
    List list;
    const u32 archive = ld32(s);
    if (!art_ready(archive)) return list.end();
    const int group = group_at(ld32(s + 0x28u));
    const std::vector<Item> &items = items_of(group);
    const int rows = static_cast<int>(items.size()), chosen = cursor_of(group), top = top_of(cursor_at(group) + 4u, rows);
    const Fade f = fade_of(s, 478);
    Texts texts(list);
    for (int i = 0; i < std::min(kShown, rows); ++i) {
        const Item &item = items[static_cast<std::size_t>(top + i)];
        const int y = shown_y(i);
        const bool here = top + i == chosen;
        if (item.what == Item::done) list.bar_colour(3);  // green, as on the game's pages
        if (f.settled) list.bar(-0xC2, y, i, here);
        list.picture(kArt, label_picture(label_of(item), here), std::min(30, f.start - 48 * i), y, f.label);
        if (item.what < Item::open) list.line(y + 29, f.all);
        draw_values(list, texts, archive, item, y, f.all);
    }
    texts.end();
    list.bar_colour(0);
    std::string turn;
    if (group != kNames) {
        const int first = of_settings(group) ? kFirstSettingsGroup : 1, many = of_settings(group) ? kSettingsGroups : kFirstSettingsGroup - 1;
        turn = std::string(effects::xbox_buttons() ? "LB/RB: " : "L1/R1: ") + kGroupNames[group] + " (" + std::to_string(group - first + 1) + " of " + std::to_string(many) + ")";
    }
    explain(list, text_of(items[static_cast<std::size_t>(chosen)], group), turn.empty() ? nullptr : turn.c_str(), f.all);
    return list.end();
}

// The game's SETTINGS page with the names of our groups between its last row and DONE: its labels (pictures 9 to 15) and the five difficulties
// (31 to 35 chosen, 46 to 50 not), drawn as 6C0170 does. Its own cursor is s + 520.
constexpr u32 kSettingsRow = 0x520u;
constexpr int kLastSetting = 5, kSettingsDone = 6, kDoneRow = kSettingsDone + kSettingsGroups;
static_assert(kDoneRow + 1 == kShown);

u32 draw_settings(u32 s) {
    List list;
    const u32 archive = ld32(s);
    if (!art_ready(archive)) {
        list.call(kDrawSettings, {static_cast<int>(s)});
        return list.end();
    }
    if (ld32(s + 0x20u) & 1u) st32(kOnOurs, ld32(kReturn));  // from one of our groups: on its name again
    else if (ld32(s + 0x28u) == ld32(s + 0x2Cu)) st32(kReturn, 0);
    const int ours = std::clamp(static_cast<int>(ld32(kOnOurs)), 0, kSettingsGroups);
    const int cursor = static_cast<int>(ld32(s + kSettingsRow)), chosen = ours ? kLastSetting + ours : cursor == kSettingsDone ? kDoneRow : cursor;
    const Fade f = fade_of(s, 478);
    for (int i = 0; i <= kDoneRow; ++i) {
        const int y = shown_y(i), x = std::min(30, f.start - 48 * i);
        if (i == kDoneRow) list.bar_colour(3);
        if (f.settled) list.bar(-0xC2, y, i, i == chosen);
        if (i > kLastSetting && i < kDoneRow) {
            list.picture(kArt, label_picture(kLabelGroups + kFirstSettingsGroup - 1 + i - kLastSetting - 1, i == chosen), x, y, f.label);
            continue;
        }
        list.picture(archive, 9 + (i == kDoneRow ? kSettingsDone : i), x, y, f.label, i == chosen ? 128 : 56);
        if (i) continue;
        list.line(y + 29, f.all);
        static constexpr int kWidths[5] = {0x50, 0x40, 0x58, 0x40, 0x48};
        for (int n = 0, across = 0xF2; n < 5; across += kWidths[n++]) list.picture(archive, (n == static_cast<int>(ld8(0x00501321u)) ? 0x1F : 0x2E) + n, across, y + 2, f.all);
    }
    list.bar_colour(0);
    if (ours) explain(list, kGroupTexts[kFirstSettingsGroup + ours - 1], nullptr, f.all);
    return list.end();
}

struct Buttons {
    u32 pressed, repeated;
    Buttons() : pressed(ld32(0x0036D3BCu) & 0xFFFFu), repeated(ld32(0x0036D3BCu) >> 16) {}
};
constexpr u32 kStart = 0x8, kUp = 0x10, kRight = 0x20, kDown = 0x40, kLeft = 0x80, kL1 = 0x400, kR1 = 0x800, kTriangle = 0x1000, kCross = 0x4000;

void go_to(List &list, u32 s, int page, int row, int sound) {
    st32(s + 0x2Cu, static_cast<u32>(page));
    st32(s + 0x20u, ld32(s + 0x20u) | 2u);
    list.call(0x00268A70u, {});                      // the heading leaves
    list.call(0x00268060u, {row, 0x200, 0x20, 0, 0});  // the bar starts on that row
    list.sound(sound);
}

// To one of our groups: on whichever of our two pages is not shown now.
void go_group(List &list, u32 s, int group, int sound) {
    const int page = ld32(s + 0x28u) == static_cast<u32>(kPage) ? kEffectsPage : kPage;
    st32(kGroupAt + 4u * (page == kEffectsPage), static_cast<u32>(group));
    go_to(list, s, page, cursor_of(group) - top_of(cursor_at(group) + 4u, static_cast<int>(items_of(group).size())), sound);
}
// Out of a group: to the names it stands with.
void leave_group(List &list, u32 s, int group, int sound) {
    if (group == kNames) return go_to(list, s, 0, kMainRow, sound);
    if (!of_settings(group)) {
        st32(cursor_at(kNames), static_cast<u32>(group - 1));
        return go_group(list, s, kNames, sound);
    }
    const int n = group - kFirstSettingsGroup + 1;
    st32(kReturn, static_cast<u32>(n));
    go_to(list, s, kSettingsPage, kLastSetting + n, sound);
}

u32 input_main(u32 s) {
    List list;
    const Buttons b;
    const u32 archive = ld32(s);
    const bool ours = art_ready(archive) && !ld32(s + 8u) && !ld32(s + 0xCu) && !ld32(s + 0x10u);
    const int row = static_cast<int>(ld32(s + 0x30u));
    int next = -1;
    if (ours && b.repeated & kUp) next = row == 0 ? kMainRow : row == kMainRow ? kMainRow - 1 : -1;
    else if (ours && b.repeated & kDown) next = row == kMainRow - 1 ? kMainRow : row == kMainRow ? 0 : -1;
    const bool enter = ours && next < 0 && row == kMainRow && !(b.repeated & (kUp | kDown)) && b.pressed & kCross;
    if (next < 0 && !enter) {
        list.call(kInputMain, {static_cast<int>(s)});
        return list.end();
    }
    list.call(0x00268950u, {static_cast<int>(archive), 1});
    if (enter) {
        for (int g = 0; g < kFirstSettingsGroup; ++g) st32(cursor_at(g), 0), st32(cursor_at(g) + 4u, 0);
        go_group(list, s, kNames, 1);
    } else {
        st32(s + 0x30u, static_cast<u32>(next));
        list.sound(0);
    }
    return list.end();
}

u32 input_settings(u32 s) {
    List list;
    const Buttons b;
    const bool ready = art_ready(ld32(s));
    const u32 cursor = ld32(s + kSettingsRow);
    const int ours = ready ? std::clamp(static_cast<int>(ld32(kOnOurs)), 0, kSettingsGroups) : 0;
    const auto to_game = [&](int row) {
        st32(kOnOurs, 0);
        st32(s + kSettingsRow, static_cast<u32>(row));
        list.sound(0);
    };
    const auto to_ours = [&](int n) {
        st32(kOnOurs, static_cast<u32>(n));
        list.sound(0);
    };
    if (!ours) {
        if (ready && b.repeated & kUp && cursor == kSettingsDone) {
            to_ours(kSettingsGroups);
        } else if (ready && !(b.repeated & kUp) && b.repeated & kDown && cursor == kLastSetting) {
            to_ours(1);
        } else {
            list.call(kInputSettings, {static_cast<int>(s)});
            return list.end();
        }
    } else if (b.repeated & kUp) {
        if (ours == 1) to_game(kLastSetting);
        else to_ours(ours - 1);
    } else if (b.repeated & kDown) {
        if (ours == kSettingsGroups) to_game(kSettingsDone);
        else to_ours(ours + 1);
    } else if (b.pressed & kCross) {
        st32(cursor_at(kFirstSettingsGroup + ours - 1), 0);
        st32(cursor_at(kFirstSettingsGroup + ours - 1) + 4u, 0);
        go_group(list, s, kFirstSettingsGroup + ours - 1, 1);
        return list.end();
    } else if (b.pressed & kStart) {
        to_game(kSettingsDone);
    } else if (b.pressed & kTriangle) {
        st32(kOnOurs, 0);
        list.call(kInputSettings, {static_cast<int>(s)});  // back, and its own changes taken back
        return list.end();
    }
    list.call(0x00268950u, {static_cast<int>(ld32(s)), 8});  // the heading
    return list.end();
}

// `once`: cross, which goes round; the arrows stop at the ends
bool change_ours(int n, int step, bool once) {
    GraphicsSettings now = graphics_settings();
    int &value = now.*kOurSettings[n];
    const int first = kOurFirst[n], last = kOurLast[n], want = once ? (value < last ? value + 1 : first) : std::clamp(value + step, first, last);
    if (want == value) return false;
    value = want;
    set_graphics_settings(now);
    return true;
}

// DEFAULT: the page it stands on, and nothing else.
void as_at_first(int group) {
    if (group == kEffectsGroup) return effects::set({});
    const GraphicsSettings first;
    GraphicsSettings now = graphics_settings();
    if (group == kCameraGroup) {
        now.field_of_view = first.field_of_view, now.camera_height = first.camera_height;
        for (const Ours n : {kStickCamera, kInvert, kCenter}) now.*kOurSettings[n] = first.*kOurSettings[n];
    } else if (group == kDetailGroup) {
        now.view_distance = first.view_distance, now.soldier_distance = first.soldier_distance, now.on_screen = first.on_screen, now.squad_size = first.squad_size;
        now.soldier_detail = first.soldier_detail, now.shadow_distance = first.shadow_distance, now.texture_filter = first.texture_filter;
    }
    set_graphics_settings(now);
}

u32 input_group(u32 s) {
    List list;
    if (!art_ready(ld32(s))) {
        go_to(list, s, 0, kMainRow, 2);
        return list.end();
    }
    const int group = group_at(ld32(s + 0x28u));
    const std::vector<Item> &items = items_of(group);
    if (of_settings(group)) list.call(0x00268950u, {static_cast<int>(ld32(s)), 8});
    else list.call(0x00268950u, {static_cast<int>(kArt), kArtHeading});
    const Buttons b;
    const int rows = static_cast<int>(items.size()), at = cursor_of(group);
    const Item item = items[static_cast<std::size_t>(at)];
    const auto choose = [&](int next) {
        st32(cursor_at(group), static_cast<u32>(next));
        show_row(cursor_at(group) + 4u, next, rows);
        list.sound(0);
    };
    if (b.repeated & (kUp | kDown)) {
        choose((at + (b.repeated & kUp ? rows - 1 : 1)) % rows);
    } else if (b.repeated & (kLeft | kRight)) {
        const int step = b.repeated & kLeft ? -1 : 1;
        if (item.what == Item::row ? change(item.n, step) : item.what == Item::effect ? change_effect(item.n, step) : item.what == Item::ours && change_ours(item.n, step, false)) list.sound(0);
    } else if (b.pressed & (kL1 | kR1) && group != kNames) {
        const int first = of_settings(group) ? kFirstSettingsGroup : 1, many = of_settings(group) ? kSettingsGroups : kFirstSettingsGroup - 1;
        go_group(list, s, first + (group - first + (b.pressed & kL1 ? many - 1 : 1)) % many, 0);
    } else if (b.pressed & kTriangle) {
        leave_group(list, s, group, 2);
    } else if (b.pressed & (kCross | kStart) && item.what == Item::done) {
        leave_group(list, s, group, 1);
    } else if (b.pressed & kStart) {
        choose(rows - 1);
    } else if (b.pressed & kCross && item.what == Item::open) {
        go_group(list, s, item.n, 1);
    } else if (b.pressed & kCross && item.what == Item::ours) {
        if (change_ours(item.n, 1, true)) list.sound(0);
    } else if (b.pressed & kCross && item.what == Item::standard) {
        as_at_first(group);
        list.sound(1);
    }
    return list.end();
}

// ---- IMPORT: the saves found on this PC, then OTHER FILE and DONE. The cursor counts the saves; from kAfterSaves on it is one of the two rows after them, so
// that it stays there while more saves are found.
// Eight rows here: nine full of letters were 666 pieces of the 658 a frame has room for (its count: 3917C0, 70 bytes each), and the heading was gone.
constexpr int kImportShown = 8;
constexpr int kAfterSaves = 0x1000;
std::string g_said;  // what came of the last choice, until the cursor moves

int import_cursor(int saves) {
    const int at = static_cast<int>(ld32(kImportRow));
    return at >= kAfterSaves ? saves + std::min(at - kAfterSaves, 1) : std::clamp(at, 0, saves);
}
int import_top(int rows, int chosen) {
    const int most = std::max(0, rows - kImportShown), top = std::clamp(static_cast<int>(ld32(kImportTop)), 0, most);
    return std::clamp(std::clamp(top, std::max(0, chosen + 1 + (chosen + 1 < rows) - kImportShown), std::max(0, chosen - 1)), 0, most);
}

u32 draw_import(u32 s) {
    List list;
    if (!art_ready(ld32(s))) return list.end();
    card_import::stay_open();
    const std::vector<card_import::Row> found = card_import::rows();
    const int saves = static_cast<int>(found.size()), rows = saves + 2, chosen = import_cursor(saves), top = import_top(rows, chosen);
    const Fade f = fade_of(s, 478);
    Texts texts(list);
    for (int i = 0; i < kImportShown && top + i < rows; ++i) {
        const int row = top + i, y = shown_y(i), x = std::min(30, f.start - 48 * i);
        if (row == saves + 1) list.bar_colour(3);
        if (f.settled) list.bar(-0xC2, y, i, row == chosen);
        if (row >= saves) {
            list.picture(kArt, label_picture(row == saves ? kLabelFile : static_cast<int>(kDone), row == chosen), x, y, f.label);
            continue;
        }
        const card_import::Row &r = found[static_cast<std::size_t>(row)];
        const int bright = row == chosen ? 128 : 84;
        texts.write(r.game == card_import::Game::legends ? "Xtreme Legends" : "Samurai Warriors", x + 12, y + 8, bright, f.all, 12, 20);
        texts.write(r.date, x + 210, y + 8, bright, f.all, 12, 20);
        texts.write(r.taken ? "Copied" : r.file, x + 340, y + 8, bright, f.all, 12, 20);
        list.line(y + 29, f.all);
    }
    list.bar_colour(0);
    std::string text = g_said;
    if (card_import::browsing()) text = "Choose a memory card or a save in the window.";
    else if (!text.empty()) {}
    else if (chosen < saves) text = found[static_cast<std::size_t>(chosen)].taken ? "This one is on your card now. DONE loads it." : "A save " + found[static_cast<std::size_t>(chosen)].where + ". Choose it to copy it onto your card.";
    else if (chosen == saves + 1) text = card_import::copied() ? "Loads your saves, then back to the title." : "Back to the title.";
    else if (!card_import::first_look_done()) text = "Looking for saves of PCSX2 and on USB drives...";
    else text = saves ? "Choose a memory card or a save yourself." : "No saves found. Put in a USB drive, or choose a file.";
    texts.write(text, 0x28, 0x172, 128, f.all, 12, 20);
    texts.end();
    return list.end();
}

u32 input_import(u32 s) {
    List list;
    const auto leave = [&](int sound) {
        g_said.clear();
        st32(kBackFromImport, 1);
        st32(kCopied, static_cast<u32>(card_import::reload()));
        list.call(0x001CABB0u, {0x14});  // the picture gets dark, and Options ends: what the game does for triangle on its first page (6BBABC)
        list.call(0x00268A70u, {});
        st32(s + 0x24u, 1);
        list.sound(sound);
        return list.end();
    };
    if (!art_ready(ld32(s))) return leave(2);
    list.call(0x00268950u, {static_cast<int>(kArt), kArtImport});
    const Buttons b;
    const int saves = static_cast<int>(card_import::rows().size()), rows = saves + 2, chosen = import_cursor(saves);
    const auto choose = [&](int next, bool quiet = false) {
        st32(kImportRow, static_cast<u32>(next >= saves ? kAfterSaves + next - saves : next));
        st32(kImportTop, static_cast<u32>(import_top(rows, next)));
        if (quiet) return;
        g_said.clear();
        list.sound(0);
    };
    if (card_import::browsing()) return list.end();
    if (std::size_t row = 0; card_import::news(g_said, row)) {
        if (row < static_cast<std::size_t>(saves)) choose(static_cast<int>(row), true);
    } else if (b.repeated & (kUp | kDown)) {
        choose((chosen + (b.repeated & kUp ? rows - 1 : 1)) % rows);
    } else if (b.pressed & kTriangle || (b.pressed & (kCross | kStart) && chosen == saves + 1)) {
        return leave(b.pressed & kTriangle ? 2 : 1);
    } else if (b.pressed & kStart) {
        choose(saves + 1);
    } else if (b.pressed & kCross && chosen == saves) {
        g_said.clear();
        card_import::browse();
        list.sound(1);
    } else if (b.pressed & kCross) {
        g_said = card_import::take(static_cast<std::size_t>(chosen));
        choose(chosen, true);
        list.sound(1);
    }
    return list.end();
}

u32 open_import(u32 s) {
    st32(kImport, 2);
    st32(kImportRow, 0);
    st32(kImportTop, 0);
    g_said.clear();
    card_import::open_page();
    st32(s + 0x28u, static_cast<u32>(kPage));
    st32(s + 0x2Cu, static_cast<u32>(kPage));
    return draw_import(s);
}

}  // namespace

// Every frame: while the Options overlay is in memory, its tables know our routines.
void frame() {
    if ((ld32(kCode) & 0xFFFF0000u) != kFirstWord || (ld32(kDrawTable + 4u) != kDrawSettings && ld32(kDrawTable + 4u) != kCode + 0x20u) ||
        (ld32(kInputTable + 4u) != kInputSettings && ld32(kInputTable + 4u) != kCode + 0x30u)) return;
    if (ld32(kDrawTable) != kDrawMain && ld32(kDrawTable) != kCode) return;
    if (ld32(kDrawTable + 4u * kEffectsPage) == kCode + 0x20u && ld32(kDrawTable + 4u) == kCode + 0x20u && ld32(kDrawTable) == kCode) return;
    st32(kDrawTable + 4u * kSettingsPage, kCode + 0x20u);
    st32(kInputTable + 4u * kSettingsPage, kCode + 0x30u);
    st32(kDrawTable + 4u * kPage, kCode + 0x20u);
    st32(kInputTable + 4u * kPage, kCode + 0x30u);
    st32(kDrawTable + 4u * kEffectsPage, kCode + 0x20u);  // (the same routines: calls() sees which page it is)
    st32(kInputTable + 4u * kEffectsPage, kCode + 0x30u);
    st32(kInputTable, kCode + 0x10u);
    st32(kDrawTable, kCode);
}

// System call 0xA0, made by our routines: the list of what they call then.
u32 calls(u32 s, u32 kind) {
    const bool settings = ld32(s + 0x28u) == static_cast<u32>(kSettingsPage);
    if (kind == kMainDraw && ld32(kImport)) {
        if (ld32(kImport) == 1 && ld32(s + 0x20u) & 1u) return open_import(s);
        st32(kImport, 0);  // (OPTIONS itself was chosen this time)
    }
    if (kind >= kPageDraw && !settings && ld32(kImport) == 2) return kind == kPageDraw ? draw_import(s) : input_import(s);
    switch (kind) {
    case kMainDraw: return draw_main(s);
    case kMainInput: return input_main(s);
    case kPageDraw: return settings ? draw_settings(s) : draw_group(s);
    default: return settings ? input_settings(s) : input_group(s);
    }
}

}  // namespace ps2::options_page
