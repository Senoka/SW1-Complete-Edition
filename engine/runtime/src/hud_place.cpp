// The HUD in widescreen: every part keeps its own proportions and stays at the edge of the screen it belongs to.
//
// The game is patched so that the routines that draw the HUD are called through wrappers (tools/make_pnach.py, "Natural-scale HUD"; graphics_code.py,
// hud_section). A wrapper remembers where the drawing lists ended, lets the routine draw, and then asks here for what was added to be moved: system
// call 0xA7 for the main list, 0xA8 for the eleven layers. This was game code before (0F0000 to 0F1004 of the user's patch) and had two faults:
//   - Parts without a fixed place were held to whichever third of the screen their middle was in, so the enemy's bar, a sliding message or the
//     head of an enemy who speaks went to the middle, and a smaller HUD pulled them away from their edge. Now each one has its edge (side()).
//   - A picture's data that comes in a packet of its own was read as if it were corners. Whatever looked like one was moved: wrong colours in
//     the heads. Now what a picture tag announces is counted and left alone (Reader::picture).
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace ps2::hud {
namespace {

using u32 = std::uint32_t;
using i32 = std::int32_t;

// The block of settings (the first words are written by apply_graphics and the widescreen patches).
constexpr u32 kBlock = 0x000F3F00u, kOn = kBlock + 8, kFrame = kBlock + 0xC, kUsed = kBlock + 0x10, kChanged = kBlock + 0x54;
constexpr u32 kCopies = 0x07400000u, kCopySize = 0x40000u, kChanges = 0x07480000u, kMostChanges = 0x1000u;
constexpr u32 kLayers = 0x0036D660u, kSwitches = 0x00521440u, kSplit = 0x40u;
constexpr u32 kLabelPoint = 0x80 + 0x170;  // from the wrapper's stack on: 236870's own +170
constexpr i32 kLeft = 0x6C00, kTop = 0x7900, kRight = 0x9400, kBottom = 0x8700, kMiddle = 0x8000;
// The box for messages, army reports and speech: what it shows (1, 2: a line in the middle, 3: speech), who speaks (0: left), its packets for each of two frames.
constexpr u32 kTalk = 0x005EDA30u, kTalkKind = kTalk + 0x4B20u, kTalkSpeaker = kTalk + 0x4B30u, kTalkSize = 0x2450u;
enum Part : u32 { kFixed, kVersus, kEnemy, kHits, kCount, kClock, kCounter, kTalking, kMission };
enum Mode : u32 { kLabels = 10, kGuess = 11, kNoSplit = 0x10, kByPlayer = 0x20 };

struct Corner {
    u32 at, y;  // where its x stands; its y so many bytes further
};
struct Box {
    i32 x0 = 0x7FFFFFFF, y0 = 0x7FFFFFFF, x1 = 0, y1 = 0;
    bool empty() const { return x0 == 0x7FFFFFFF; }
    void add(i32 x, i32 y) { x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y); }
};
struct Piece {
    u32 data, quads;
    u32 where = 0;  // the word that points to the data when it is not in the list itself (then a copy is moved)
    u32 node = 0;   // a layer's packet
    std::size_t corners = 0, corners_end = 0, scissors = 0, scissors_end = 0;
    Box box;
};
std::vector<Piece> g_pieces;
std::vector<Corner> g_corners;
std::vector<u32> g_scissors;

bool on_screen(i32 x, i32 y) {
    if (x < 0x4C00 || x > 0xB400 || y < 0x5900 || y > 0xA700) return false;
    return !((x == kLeft || x == kRight) && (y == kTop || y == kBottom || y == kMiddle));  // whole pictures (fades) stay as they are
}

// Finds the corners and the clipping of a list's packets, one packet after the other.
struct Reader {
    u32 picture = 0;  // quadwords of a picture that are still to come
    u32 direct = 0;   // quadwords of a transfer to the GS that go on in the next packet

    void corner(Piece &p, u32 at, u32 y) {
        const i32 a = ld16(at), b = ld16(at + y);
        if (!on_screen(a, b)) return;
        g_corners.push_back({at, y});
        p.box.add(a, b);
    }

    void gs(Piece &p, u32 t, const u32 end) {
        while (t < end) {
            if (picture) {
                const u32 n = std::min(picture, (end - t) / 16);
                picture -= n, t += n * 16;
                if (!n) return;
                continue;
            }
            const u32 w0 = ld32(t), w1 = ld32(t + 4), regs[2] = {ld32(t + 8), ld32(t + 12)};
            const u32 loops = w0 & 0x7FFFu, kind = w1 >> 26 & 3, count = w1 >> 28 ? w1 >> 28 : 16;
            t += 16;
            if (kind >= 2) {
                picture = loops;
                continue;
            }
            const auto what = [&](u32 r) { return regs[r / 8] >> (r % 8 * 4) & 15u; };
            const auto is_corner = [](u32 r) { return (r & 0xF6u) == 4; };  // XYZF2, XYZ2, XYZF3, XYZ3
            if (kind == 0) {
                for (u32 i = 0; i < loops; ++i)
                    for (u32 r = 0; r < count; ++r, t += 16) {
                        if (t >= end) return;
                        if (what(r) == 14) {
                            const u32 address = ld8(t + 8);
                            if ((address & 0xFEu) == 0x40u) g_scissors.push_back(t);
                            else if (is_corner(address)) corner(p, t, 2);
                        } else if (is_corner(what(r))) {
                            corner(p, t, 4);
                        }
                    }
            } else {
                for (u32 i = 0; i < loops; ++i)
                    for (u32 r = 0; r < count; ++r, t += 8) {
                        if (t >= end) return;
                        if (is_corner(what(r))) corner(p, t, 2);
                    }
                if (loops * count & 1) t += 8;
            }
        }
    }

    void read(Piece &p, bool all_direct) {
        p.corners = g_corners.size(), p.scissors = g_scissors.size();
        u32 t = p.data;
        const u32 end = p.data + p.quads * 16;
        if (all_direct) {
            gs(p, t, end);
        } else {
            while (t < end) {
                if (direct) {
                    const u32 n = std::min(direct, (end - t) / 16);
                    if (!n) break;
                    gs(p, t, t + n * 16);
                    direct -= n, t += n * 16;
                    continue;
                }
                const u32 code = ld32(t), command = code >> 24 & 0x7Fu;
                t += 4;
                if ((command & 0x7Eu) == 0x50u) {
                    direct = code & 0xFFFFu ? code & 0xFFFFu : 0x10000u;
                    t = (t + 15) & ~15u;
                } else if (command == 0x20u) {
                    t += 4;
                } else if ((command & 0x7Eu) == 0x30u) {
                    t += 16;
                } else if (command == 0x4Au) {
                    t = ((t + 7) & ~7u) + (code >> 16 & 0xFFu ? code >> 16 & 0xFFu : 0x100u) * 8;
                } else if (command >= 0x60u) {
                    const u32 n = code >> 16 & 0xFFu ? code >> 16 & 0xFFu : 0x100u, bits = 32u >> (command & 3u);
                    t += (n * ((command >> 2 & 3u) + 1) * bits + 31) / 32 * 4;
                }
            }
        }
        p.corners_end = g_corners.size(), p.scissors_end = g_scissors.size();
    }
};

// Which third of low to high the middle of a to b is in: 0, 1 or 2.
u32 third(i32 a, i32 b, i32 low, i32 high) {
    const i32 step = (high - low) * 0x5556 >> 16, middle = (a + b) >> 1;
    return middle < low + step ? 0 : middle < low + 2 * step ? 1 : 2;
}

// Where a part belongs: 0 to 8, column by column from the top left, as in the original picture.
u32 side(u32 part, const Box &all, i32 top, i32 bottom, bool split) {
    const u32 column = third(all.x0, all.x1, kLeft, kRight), row = third(all.y0, all.y1, top, bottom);
    switch (part) {
    case kVersus: case kEnemy: return 0;                       // the life of who is being fought
    case kHits: return (split ? row : 0) * 3 + 2;              // under the map
    case kCount: return (split ? row : 2) * 3;                 // over the player's life
    case kClock: case kMission: return (split ? row : 2) * 3 + 2;  // over the number of defeated
    case kTalking: return (split ? row : 2) * 3 + 1;
    default: return row * 3 + column;
    }
}

// Speech: the packets of the one on the left, of the one on the right, and all others (the balloon and what it says) with whoever speaks.
u32 talker(u32 node) {
    if (const u32 from = node - (kTalk + 0x280u); from < 2 * kTalkSize) {
        const u32 n = from % kTalkSize;
        if (n < 0x2A0u || (n >= 0x1110u && n < 0x1AB0u)) return 0;
        if (n < 0x540u || n >= 0x1AB0u) return 2;
    }
    return ld32(kTalkSpeaker) ? 2 : 0;
}

struct Spot {  // the point everything keeps its place to, and what is left of the distance
    i32 x, y, sx, sy;
    bool scissors, band, whole = true;  // whole: edges between two pixels go to the next one first, as the console draws them (pieces side by side may leave half a pixel)
};

void move(Piece &p, const Spot &s) {
    if (p.corners == p.corners_end) return;
    u32 shift = 0;
    if (p.where) {  // the game may use this packet again: a copy is moved
        const u32 used = ld32(kUsed), size = p.quads * 16;
        if (used + size > kCopySize) return;
        st32(kUsed, used + size);
        const u32 to = kCopies + ld32(kFrame) * kCopySize + used;
        for (u32 i = 0; i < size; i += 8) st64(to + i, ld64(p.data + i));
        st32(p.where, to);
        shift = to - p.data;
    }
    const auto scaled = [](i32 v, i32 around, i32 by) { return static_cast<i32>(static_cast<std::int64_t>(v - around) * by >> 16) + around; };
    // Never on a half pixel: such pieces are drawn by the finer samples (gpu.cpp, kFineAcross), those of the game's own size by whole pixels.
    const auto placed = [&](i32 v, i32 around, i32 by) {
        if (by == 0x10000) return static_cast<std::uint16_t>(v);
        const i32 to = scaled(s.whole ? (v + 15) & ~15 : v, around, by);
        return static_cast<std::uint16_t>((to & 15) == 8 ? to + 1 : to);
    };
    for (std::size_t i = p.corners; i < p.corners_end; ++i) {
        const u32 x = g_corners[i].at + shift, y = x + g_corners[i].y;
        if (!s.band) st16(x, placed(ld16(x), s.x, s.sx));
        st16(y, placed(ld16(y), s.y, s.sy));
    }
    if (!s.scissors) return;
    for (std::size_t i = p.scissors; i < p.scissors_end; ++i) {
        const u32 at = g_scissors[i] + shift, x = ld32(at), y = ld32(at + 4);
        if (!(x & 0x7FFu) && (x >> 16 & 0x7FFu) >= 0x27Eu) continue;  // the whole width
        const auto line = [&](u32 v, i32 zero, i32 around, i32 by) {
            return static_cast<u32>(std::clamp((scaled((static_cast<i32>(v & 0x7FFu) + zero) << 4, around, by) >> 4) - zero, 0, 0x7FF));
        };
        if (!s.band) st32(at, line(x, 0x6C0, s.x, s.sx) | line(x >> 16, 0x6C0, s.x, s.sx) << 16);
        st32(at + 4, line(y, 0x790, s.y, s.sy) | line(y >> 16, 0x790, s.y, s.sy) << 16);
    }
}

}  // namespace

// kind 0: the main list, from a on. kind 1: the layers; a points to the last packet each had before. word: the mode, the part's number from bit 8 on.
// stack: the wrapper's.
u32 call(u32 kind, u32 a, u32 word, u32 player, u32 stack) {
    if (!ld32(kOn)) return 0;
    if (const u32 frame = ld32(0x70000310u) & 1; ld32(kFrame) != frame) st32(kFrame, frame), st32(kUsed, 0);
    g_pieces.clear(), g_corners.clear(), g_scissors.clear();
    if (kind == 0) {
        Reader reader;
        const u32 end = ld32(0x70000318u) & 0x0FFFFFFFu;
        for (u32 t = a & 0x0FFFFFFFu; t < end;) {
            const u32 tag = ld32(t), id = tag >> 28 & 7, quads = tag & 0xFFFFu, to = ld32(t + 4);
            const bool direct = ld32(t + 12) >> 25 == 0x28;
            const u32 at = t;
            t += 16;
            if (id == 1) {
                g_pieces.push_back({t, quads});
                t += quads * 16;
            } else if ((id == 3 || id == 4) && !(to >> 31)) {
                g_pieces.push_back({to & 0x0FFFFFFFu, quads, at + 4});
            } else {
                continue;
            }
            reader.read(g_pieces.back(), direct);
        }
    } else {
        for (u32 layer = 0; layer < 11; ++layer) {
            Reader reader;
            const u32 last = kLayers + layer * 0x20;
            u32 node = ld32(a + layer * 4);
            if (node) node = ld32(node);
            for (; node && node != last; node = ld32(node)) {
                if (ld32(node + 0x14) >> 25 != 0x28) continue;
                g_pieces.push_back({ld32(node + 8) & 0x0FFFFFFFu, ld32(node + 12) & 0xFFFFu, node + 8, node});
                reader.read(g_pieces.back(), true);
            }
        }
    }
    Box all;
    for (const Piece &p : g_pieces)
        if (!p.box.empty()) all.add(p.box.x0, p.box.y0), all.add(p.box.x1, p.box.y1);
    if (all.empty()) return 0;

    const u32 part = word >> 8 & 15, mode = word & 15;
    const bool split = ld32(kSwitches) & kSplit;
    i32 top = kTop, bottom = kBottom;
    if (split && !(word & kNoSplit)) {
        const bool upper = word & kByPlayer ? player == 0 : (all.y0 + all.y1) >> 1 < kMiddle;
        (upper ? bottom : top) = kMiddle;
    }
    const u32 place = mode == kGuess ? side(part, all, top, bottom, split) : mode;
    const u32 talk = part == kTalking ? ld32(kTalkKind) : 0;
    static const bool log = std::getenv("PS2_HUD_LOG") != nullptr;
    if (log && part)
        std::fprintf(stderr, "[hud] part %u kind %u at %u: %d..%d, %d..%d %%\n", part, talk, place, (all.x0 - kLeft) / 102, (all.x1 - kLeft) / 102, (all.y0 - kTop) / 36, (all.y1 - kTop) / 36);
    const auto word_at = [](u32 at) { return static_cast<i32>(ld32(at)); };
    const i32 xs[3] = {kLeft, (kLeft + kRight) >> 1, kRight}, ys[3] = {top, (top + bottom) >> 1, bottom};
    for (Piece &p : g_pieces) {
        Spot spot{0, 0, word_at(kBlock), word_at(kBlock + 4), true, false};
        if (mode == kLabels) {  // the name and the life over somebody: around the point the game has for this person
            spot = {word_at(stack + kLabelPoint), word_at(stack + kLabelPoint + 4), word_at(kBlock + 0x18), word_at(kBlock + 0x1C), false, false, false};
        } else {
            u32 at = place;
            if (part == kVersus && p.box.y0 + p.box.y1 > top + bottom) at = 6;  // (what the player carries is drawn there too: over the player's life)
            else if (talk == 3) at = place / 3 * 3 + talker(p.node);
            else if (talk) spot.band = p.box.x0 == kLeft || p.box.x1 == kRight;  // the dark band behind a message goes from edge to edge
            spot.x = xs[at % 3], spot.y = ys[at / 3];
        }
        if (kind == 0) {
            move(p, spot);
            continue;
        }
        // the end of the frame puts the packets' own data back, once its list is made (0F0724)
        const u32 n = ld32(kChanged), before = ld32(p.where);
        if (n >= kMostChanges) break;
        move(p, spot);
        if (ld32(p.where) == before) continue;
        st32(kChanges + n * 8, p.node), st32(kChanges + n * 8 + 4, before);
        st32(kChanged, n + 1);
    }
    return 0;
}

}  // namespace ps2::hud
