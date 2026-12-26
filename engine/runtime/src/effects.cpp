// The effects of the second GRAPHICS page (ps2/effects.hpp): their settings, and what the game's drawing says to them.
//
// The game's drawing routines call us at three points of a battle's picture (tools/graphics_code.py, effects_section): before and after
// the people, and when everything but the HUD is drawn. Each time a small packet goes into the game's own drawing list, so that it
// reaches the drawing at the right place: writes to the register 0x7F, which the console's GS does not have (gs.cpp).
#include "ps2/effects.hpp"
#include "ps2/between.hpp"
#include "ps2/hidden.hpp"
#include "ps2/lighter.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ps2::effects {
namespace {

using u32 = std::uint32_t;

// All settings in one word, three bits each: read by the drawing thread while a menu changes them.
static_assert(kCount * 3 <= 64);
std::uint64_t packed(const Values &v) {
    std::uint64_t w = 0;
    for (int i = 0; i < kCount; ++i) w |= static_cast<std::uint64_t>(v[static_cast<std::size_t>(i)] < 0 ? 0 : v[static_cast<std::size_t>(i)] > kRows[i].last ? kRows[i].last : v[static_cast<std::size_t>(i)]) << (3 * i);
    return w;
}
std::atomic<std::uint64_t> g_now{0};

// PS2_FX=4 (a preset) or PS2_FX=shadows:4,weather:1,... : the effects of a run without a window; the menu's and keys.ini's are not used then.
bool from_environment() {
    const char *text = std::getenv("PS2_FX");
    if (!text) return false;
    Values v{};
    std::string s = text;
    while (!s.empty()) {
        const std::size_t end = s.find(',');
        const std::string one = s.substr(0, end);
        s = end == std::string::npos ? std::string() : s.substr(end + 1);
        const std::size_t colon = one.find(':');
        if (colon == std::string::npos) {
            const int n = std::atoi(one.c_str());
            if (n >= 0 && n < kPresets) v = kPreset[n];
            continue;
        }
        for (int i = 0; i < kCount; ++i)
            if (one.substr(0, colon) == kRows[i].key) v[static_cast<std::size_t>(i)] = std::atoi(one.c_str() + colon + 1);
    }
    g_now = packed(v);
    return true;
}
const bool g_fixed = from_environment();
const bool g_upscaling_fixed = std::getenv("PS2_UPSCALE") != nullptr;  // PS2_UPSCALE=1 (FSR), 2 (DLSS): as PS2_FX
std::atomic<int> g_upscaling{g_upscaling_fixed ? std::atoi(std::getenv("PS2_UPSCALE")) : 0};
std::atomic<std::uint32_t> g_upscalers{0};

constexpr u32 kList = 0x70000318u;                             // where the next word of the drawing list goes
constexpr u32 kCamera = 0x0035D210u, kCameraIndex = 0x0035D214u;  // the camera record in use (13FED0 sets both), and which view it is
constexpr u32 kScreen = 0x100u, kLookAt = 0x290u;

// What the game says of the place. Indoors is its own test (15F230): the kind of the stage, 1 in its table for the insides of castles,
// or two bits of the battle's state together. Its weather: 0 clear, 1 clouds, 2 rain, 3 a thunderstorm, 4 and 5 snow.
u32 place() {
    const u32 stage = ld32(0x00521214u), weather = ld32(0x0052146Cu);
    const bool indoors = (stage < 58 && ld32(0x00310A90u + 32 * stage) == 1) || (ld32(0x00521440u) & 0x30u) == 0x30u;
    return (indoors ? kIndoors : 0u) | (!indoors && (weather == 2 || weather == 3) ? kRains : 0u);
}

}  // namespace

Values get() {
    const std::uint64_t w = g_now.load(std::memory_order_relaxed);
    Values v{};
    for (int i = 0; i < kCount; ++i) v[static_cast<std::size_t>(i)] = static_cast<int>((w >> (3 * i)) & 7u);
    return v;
}
void set(const Values &values) {
    if (!g_fixed) g_now = packed(values);
}
int upscaling() { return g_upscaling.load(std::memory_order_relaxed); }
void set_upscaling(int kind) {
    if (!g_upscaling_fixed) g_upscaling = kind < 0 || kind > 2 ? 0 : kind;
}
std::uint32_t upscalers() { return g_upscalers.load(std::memory_order_acquire); }
void set_upscalers(std::uint32_t kinds) { g_upscalers.store(kinds, std::memory_order_release); }
bool any() { return g_now.load(std::memory_order_relaxed) != 0 || (upscaling() && upscalers() & 1u << upscaling()); }

int preset_of(const Values &values) {
    for (int n = 0; n < kPresets; ++n) {
        bool same = true;
        for (int i = 0; i < kCount; ++i) same = same && (!in_preset(i) || values[static_cast<std::size_t>(i)] == kPreset[n][static_cast<std::size_t>(i)]);
        if (same) return n;
    }
    return -1;
}

u32 mark(u32 kind) {
    static const bool log = std::getenv("PS2_FX_LOG") != nullptr;
    static u32 said[3] = {};
    if (log && said[kind % 3]++ % 300 == 0) std::fprintf(stderr, "[fx] mark %u, list %08X, camera %08X %u\n", kind, ld32(kList), ld32(kCamera), ld8(kCameraIndex));
    static bool people = false;  // a "people begin" went out
    u32 walls = 0;  // the picture's number for hidden.cpp
    if (kind == 0) {
        const u32 record = ld32(kCamera);
        const bool good = record >= 0x00100000u && record <= 0x01FFF000u;
        lighter::before_people(good ? record + kScreen : 0u);
        walls = hidden::before_people(good && place() & kIndoors, ld32(0x00364AF0u - 0x7748u) != 2u, record + kScreen);
    }
    if (kind == 1) lighter::after_people();
    if (kind == 1 ? !people : !any() && !walls && !between::marks()) return 0;
    const u32 at = ld32(kList);
    if (at < 0x00100000u || (at & 15u) || at > 0x0FFFF000u) return 0;
    u32 words[kWords], first = 0, count = 1;
    if (kind == 2) {
        const u32 index = ld8(kCameraIndex) & 1u, record = ld32(kCamera);
        if (record < 0x00100000u || record > 0x01FFF000u) return 0;
        for (u32 i = 0; i < 16; ++i) words[kMatrix + i] = ld32(record + kScreen + 4 * i);
        for (u32 i = 0; i < 3; ++i) words[kTarget + i] = ld32(record + kLookAt + 4 * i);
        words[kView] = index;
        words[kFrame] = static_cast<u32>(frame_count());
        words[kFog] = ld32(0x0069EBA0u), words[kFog + 1] = ld32(0x0069EB9Cu);  // the game's fog: where it begins, and where nothing else is left
        words[kPlace] = place();
        count = kWords;
    } else {
        people = kind == 0;
        first = kind == 0 ? kPeopleBegin : kPeopleEnd;
        words[0] = walls;
    }
    u32 p = at;
    const auto put = [&p](u32 a, u32 b, u32 c, u32 d) {
        st32(p, a), st32(p + 4, b), st32(p + 8, c), st32(p + 12, d);
        p += 16;
    };
    put(0x10000000u | (count + 1), 0, 0x11000000u, 0x50000000u | (count + 1));  // DMA: goes on after this; VIF: FLUSH, DIRECT
    put(0x8000u | count, 1u << 28, 0xEu, 0);                                     // GIF: `count` register writes
    for (u32 i = 0; i < count; ++i) put(words[i], (first + i) | kTag << 16, kRegister, 0);
    st32(kList, p);
    return 0;
}

}  // namespace ps2::effects
