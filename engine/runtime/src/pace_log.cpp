// Where a frame's time goes. In every log: a line for each slow second of a battle, with what each part of the PC needed for a picture
// ([speed]), and one for each frame that took over a quarter of a second, with what held it up ([stall]). And two aids that are off unless asked for:
//
// PS2_WORK=1: every 100 frames a line with the milliseconds a frame took, and how long each of the three main threads worked in it.
// PS2_TRACE=<folder>: one line a frame in frames.csv there (what each thread did and waited for, how the game's own clock went, who was on the
// screen), and twice a second what the PC was busy with besides (pc.csv), with the graphics card's load, clock and watts where it is NVIDIA's.
//
// The threads' own times come from their cycle counters: they do not depend on what else runs on the PC, unlike the waits.
#include "ps2/pace_log.hpp"
#include "ps2/effects.hpp"
#include "ps2/between.hpp"
#include "ps2/lighter.hpp"
#include "ps2/memory.hpp"
#include "ps2/system.hpp"

#include "gs/gpu/gpu.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#include <unordered_map>
#endif

namespace ps2::pace_log {
namespace {

std::string folder() {
    const char *v = std::getenv("PS2_TRACE");
    return v ? v : "";
}
std::atomic<std::uint64_t> g_ns[kParts], g_times[kParts];
std::atomic<double> g_speed_ahead{0};
using Clock = std::chrono::steady_clock;

}  // namespace

bool tracing() {
    static const bool yes = !folder().empty();
    return yes;
}

bool on() {
    static const bool yes = std::getenv("PS2_WORK") != nullptr || tracing();
    return yes;
}

void add(Part part, std::uint64_t ns) {
    g_ns[part].fetch_add(ns, std::memory_order_relaxed);
    g_times[part].fetch_add(1, std::memory_order_relaxed);
}

#ifdef _WIN32
namespace {

HANDLE g_threads[3] = {};

double cycles_per_ms() {
    static const double rate = [] {
        const auto t0 = Clock::now();
        const std::uint64_t c0 = __builtin_ia32_rdtsc();
        Sleep(30);
        const std::uint64_t c1 = __builtin_ia32_rdtsc();
        return static_cast<double>(c1 - c0) / std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    }();
    return rate;
}

double milliseconds(HANDLE thread) {
    ULONG64 c = 0;
    if (!thread || !QueryThreadCycleTime(thread, &c)) return 0;
    return static_cast<double>(c) / cycles_per_ms();
}

std::uint64_t whole(const FILETIME &f) { return static_cast<std::uint64_t>(f.dwHighDateTime) << 32 | f.dwLowDateTime; }

const Clock::time_point g_began = Clock::now();
double now_ms() { return std::chrono::duration<double, std::milli>(Clock::now() - g_began).count(); }

struct Card {  // NVIDIA's own library, which comes with the driver
    void *device = nullptr;
    int(__cdecl *load)(void *, unsigned *) = nullptr, (__cdecl *clock)(void *, int, unsigned *) = nullptr, (__cdecl *power)(void *, unsigned *) = nullptr, (__cdecl *state)(void *, int *) = nullptr;
    Card() {
        const HMODULE lib = LoadLibraryExA("nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!lib) return;
        const auto get = [lib](const char *name) { return reinterpret_cast<void *>(GetProcAddress(lib, name)); };
        const auto init = reinterpret_cast<int(__cdecl *)()>(get("nvmlInit_v2"));
        const auto first = reinterpret_cast<int(__cdecl *)(unsigned, void **)>(get("nvmlDeviceGetHandleByIndex_v2"));
        load = reinterpret_cast<decltype(load)>(get("nvmlDeviceGetUtilizationRates")), clock = reinterpret_cast<decltype(clock)>(get("nvmlDeviceGetClockInfo"));
        power = reinterpret_cast<decltype(power)>(get("nvmlDeviceGetPowerUsage")), state = reinterpret_cast<decltype(state)>(get("nvmlDeviceGetPerformanceState"));
        if (!init || !first || !load || !clock || !power || !state || init() || first(0, &device)) device = nullptr;
    }
    void write(std::FILE *out) const {
        unsigned used[2] = {}, mhz = 0, milliwatts = 0;
        int p = -1;
        if (device) load(device, used), clock(device, 0, &mhz), power(device, &milliwatts), state(device, &p);
        std::fprintf(out, "%u,%u,%u,P%d,", used[0], mhz, milliwatts / 1000, p);
    }
};

// What else the PC does: all of the processor, our share of it, and the busiest other programs.
void watch_pc() {
    std::FILE *out = std::fopen((folder() + "\\pc.csv").c_str(), "w");
    if (!out) return;
    std::fprintf(out, "ms,processor_percent,game_percent,card_percent,card_mhz,card_watts,card_state,others\n");
    const Card card;
    std::unordered_map<DWORD, std::uint64_t> before;
    std::uint64_t idle0 = 0, all0 = 0, ours0 = 0;
    for (;;) {
        FILETIME a, b, idle, kernel, user;
        GetSystemTimes(&idle, &kernel, &user);
        const std::uint64_t idle1 = whole(idle), all1 = whole(kernel) + whole(user);
        FILETIME k, u;
        GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
        const std::uint64_t ours1 = whole(k) + whole(u);
        std::unordered_map<DWORD, std::uint64_t> now;
        std::array<std::pair<std::uint64_t, std::string>, 4> top{};
        const HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
        PROCESSENTRY32 e{};
        e.dwSize = sizeof e;
        for (BOOL ok = Process32First(list, &e); ok; ok = Process32Next(list, &e)) {
            if (e.th32ProcessID == GetCurrentProcessId() || !e.th32ProcessID) continue;
            const HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID);
            if (!p) continue;
            if (GetProcessTimes(p, &a, &b, &k, &u)) {
                const std::uint64_t t = whole(k) + whole(u);
                now[e.th32ProcessID] = t;
                const auto was = before.find(e.th32ProcessID);
                std::pair<std::uint64_t, std::string> here{was == before.end() ? 0 : t - was->second, e.szExeFile};
                for (auto &slot : top)
                    if (here.first > slot.first) std::swap(slot, here);
            }
            CloseHandle(p);
        }
        CloseHandle(list);
        before.swap(now);
        const double all = static_cast<double>(all1 - all0);
        if (all0 && all > 0) {
            std::fprintf(out, "%.0f,%.1f,%.1f,", now_ms(), 100.0 * (all - static_cast<double>(idle1 - idle0)) / all, 100.0 * static_cast<double>(ours1 - ours0) / all);
            card.write(out);
            for (const auto &[t, name] : top)
                if (t) std::fprintf(out, "%s %.1f; ", name.c_str(), 100.0 * static_cast<double>(t) / all);
            std::fprintf(out, "\n");
            std::fflush(out);
        }
        idle0 = idle1, all0 = all1, ours0 = ours1;
        Sleep(500);
    }
}

}  // namespace

void thread(int which) {
    thread_local bool said = false;
    if (said) return;
    said = true;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_threads[which], 0, FALSE, DUPLICATE_SAME_ACCESS);
}

namespace {

// The last 64 frames: what had been used up by the end of each.
struct Mark {
    unsigned long long number = ~0ull;
    double ms = 0, work[3] = {}, held = 0;  // held: how long the drawing stood waiting for the card or the screen
    std::uint64_t card_ns[2] = {}, card_times[2] = {}, handed[2] = {};
};
Mark g_marks[64];

Mark mark(unsigned long long number) {
    Mark m;
    m.number = number;
    m.ms = now_ms();
    for (int i = 0; i < 3; ++i) m.work[i] = milliseconds(g_threads[i]);
    for (int shown = 0; shown < 2; ++shown) {
        m.card_ns[shown] = g_ns[kCard + shown].load(std::memory_order_relaxed);
        m.card_times[shown] = g_times[kCard + shown].load(std::memory_order_relaxed);
        m.handed[shown] = g_times[kHanded + shown].load(std::memory_order_relaxed);
    }
    for (const Part p : {kAcquire, kPresent, kDrain, kPoll, kReadBack}) m.held += static_cast<double>(g_ns[p].load(std::memory_order_relaxed)) / 1e6;
    return m;
}

struct Cost {
    double took = 0, work[3] = {}, card = 0;
    void add(const Cost &c) {
        took += c.took, card += c.card;
        for (int i = 0; i < 3; ++i) work[i] += c.work[i];
    }
};
Cost g_slow, g_fine;
unsigned g_slow_seconds = 0, g_fine_seconds = 0;

void say(const char *what, const Cost &c, double n) {
    std::fprintf(stderr, "%s a picture took %.1f ms; at work for it: game %.1f, vectors %.1f, drawing %.1f, graphics card %.1f ms", what, c.took / n, c.work[0] / n,
                 c.work[1] / n, c.work[2] / n, c.card / n);
}

}  // namespace

// The card's time for a picture (without FSR or DLSS), over the frames between two marks. Only one lot of drawing at a time is timed: for both kinds
// the mean of those that were (or of the last that was), times all there were.
static double card_ms(const Mark &then, const Mark &now) {
    static double mean[2] = {};
    double sum = 0;
    for (int shown = 0; shown < 2; ++shown) {
        if (const std::uint64_t n = now.card_times[shown] - then.card_times[shown]) mean[shown] = static_cast<double>(now.card_ns[shown] - then.card_ns[shown]) / 1e6 / static_cast<double>(n);
        sum += mean[shown] * static_cast<double>(now.handed[shown] - then.handed[shown]);
    }
    return sum / static_cast<double>(now.number - then.number);
}

void speed(unsigned long long number, int percent) {
    constexpr unsigned kFrames = 60;
    static unsigned in_a_row = 0, lines = 0;
    const Mark now = mark(number), &then = g_marks[(number - kFrames) & 63u];
    const bool whole_second = then.number == number - kFrames;
    Cost c;
    if (whole_second) {
        c.took = (now.ms - then.ms) / kFrames;
        // the battle's steps are counted per refresh: a PC that is late with every refresh still counts 100 %. A refresh is due every 16.7 ms.
        percent = static_cast<int>(percent * std::min(1.0, 1001.0 / 60.0 / std::max(c.took, 1.0)) + 0.5);
        for (int i = 0; i < 3; ++i) c.work[i] = (now.work[i] - then.work[i]) / kFrames;
        c.card = card_ms(then, now);
        (percent < 95 ? g_slow : g_fine).add(c);
        ++(percent < 95 ? g_slow_seconds : g_fine_seconds);
    }
    if (percent >= 95) {
        in_a_row = 0;
        return;
    }
    ++in_a_row;
    if ((in_a_row > 5 && in_a_row % 10) || lines >= 200) return;
    ++lines;
    std::fprintf(stderr, "[speed] frame %llu: the game runs at %d %% (slow motion)", number, percent);
    if (whole_second) {
        const GraphicsSettings s = graphics_settings();
        const std::uint32_t window = gs::gpu::surface_size();
        say(":", c, 1);
        std::fprintf(stderr, " | %ux, window %u x %u, upscaling %d, effects %d, on_screen %d, squad_size %d, soldier_detail %d (now %d), view %d, soldiers %d, fps unlock %d (%.1f a frame)", gs::gpu::scale(),
                     window >> 16, window & 0xFFFFu, s.upscaling, effects::preset_of(effects::get()), s.on_screen, s.squad_size, s.soldier_detail,
                     std::max(s.soldier_detail, lighter::eased()), s.view_distance, s.soldier_distance, s.fps_unlock, between::pictures());
    }
    std::fprintf(stderr, "\n");
}

void summary() {
    if (!g_slow_seconds && !g_fine_seconds) return;
    std::fprintf(stderr, "[speed] battles: %u of %u seconds were slower than they should be\n", g_slow_seconds, g_slow_seconds + g_fine_seconds);
    if (g_slow_seconds) say("[speed]   in those", g_slow, g_slow_seconds), std::fprintf(stderr, "\n");
    if (g_fine_seconds) say("[speed]   in the others", g_fine, g_fine_seconds), std::fprintf(stderr, "\n");
}

void frame(unsigned long long number) {
    thread(0);
    g_marks[number & 63u] = mark(number);
    {
        static double was[3] = {};
        double busiest = 0;
        for (int i = 0; i < 3; ++i) {
            const double t = milliseconds(g_threads[i]);
            busiest = std::max(busiest, (t - was[i]) / (i == 2 ? between::pictures() : 1.0f));  // (the ones between are given up first, by themselves)
            was[i] = t;
        }
        // The graphics card is no thread: a weak one holds the game up while all three wait for it. Simpler soldiers save it a quarter of its time as
        // well (measured), so it counts like a thread. Its own clock leaves out FSR and DLSS and may be wrong with some drivers: it lowers the detail
        // only when the pictures really come late, and so does standing in line for the card then.
        const Mark &now = g_marks[number & 63u], &then = g_marks[(number - 12) & 63u];
        if (then.number == number - 12) {
            const double took = (now.ms - then.ms) / 12, held = (now.held - then.held) / 12;
            const bool late = took > 17.4;
            double card = card_ms(then, now) / between::pictures();
            if (late && held > 3) card = std::max(card, took);
            busiest = std::max(busiest, late ? card : std::min(card, 15.0));
        }
        lighter::load(busiest);
    }
    if (!on() || number % 100 || tracing()) return;
    static auto then = Clock::now();
    static double before[3] = {};
    static bool first = true;
    const auto now = Clock::now();
    double work[3];
    for (int i = 0; i < 3; ++i) {
        const double t = milliseconds(g_threads[i]);
        work[i] = (t - before[i]) / 100;
        before[i] = t;
    }
    if (!first) std::fprintf(stderr, "[pace] frame %llu: %.2f ms a frame; at work: game %.2f, vectors %.2f, drawing %.2f; detail eased to %d\n", number, std::chrono::duration<double, std::milli>(now - then).count() / 100, work[0], work[1], work[2], lighter::eased());
    first = false;
    then = now;
}

namespace {

void stall(unsigned long long number, double paced_ms, const std::uint64_t (&waits)[2][5]) {
    constexpr double kLong = 250;
    static double before = 0, work0[3] = {};
    static std::uint64_t ns0[kParts] = {}, times0[kParts] = {}, waits0[2][5] = {};
    static unsigned lines = 0;
    const double now = now_ms(), took = now - before;
    double work[3], part[kParts], wait[2][5];
    std::uint64_t times[kParts];
    for (int i = 0; i < 3; ++i) {
        const double t = milliseconds(g_threads[i]);
        work[i] = t - work0[i], work0[i] = t;
    }
    for (int p = 0; p < kParts; ++p) {
        const std::uint64_t v = g_ns[p].load(std::memory_order_relaxed), n = g_times[p].load(std::memory_order_relaxed);
        part[p] = static_cast<double>(v - ns0[p]) / 1e6, times[p] = n - times0[p];
        ns0[p] = v, times0[p] = n;
    }
    for (int who = 0; who < 2; ++who)
        for (int what = 0; what < 5; ++what) wait[who][what] = static_cast<double>(waits[who][what] - waits0[who][what]) / 1e6, waits0[who][what] = waits[who][what];
    const bool first = before == 0;
    before = now;
    if (first || took < kLong || ++lines > 100) return;
    std::fprintf(stderr, "[stall] frame %llu took %.0f ms; at work: game %.0f, vectors %.0f, drawing %.0f; discs %.0f (%llu reads); the game waited for: clock %.0f, vectors %.0f, pictures %.0f, "
                         "read back %.0f, state %.0f, room %.0f; the drawing for: next picture %.0f, showing it %.0f, read back %.0f, shaders %.0f, upscaler %.0f, handing over %.0f\n",
                 number, took, work[0], work[1], work[2], part[kDisc], static_cast<unsigned long long>(times[kDisc]), paced_ms, wait[0][0], wait[0][1], wait[0][2], wait[0][3], wait[0][4],
                 part[kAcquire], part[kPresent], part[kReadBack], part[kShaders], part[kUpscaler], part[kSubmit] + part[kFinish] + part[kDrain] + part[kPoll] + part[kWrite]);
}

}  // namespace

void line(unsigned long long number, double handed_ms, double paced_ms, double sound_ms, std::uint64_t shapes, const std::uint64_t (&waits)[2][5]) {
    stall(number, paced_ms, waits);
    if (!tracing()) return;
    static std::FILE *const out = [] {
        CreateDirectoryA(folder().c_str(), nullptr);
        std::FILE *f = std::fopen((folder() + "\\frames.csv").c_str(), "w");
        if (f) {
            std::fprintf(f, "ms,frame,took,handing_over,pacing,sound_queued,work_game,work_vectors,work_drawing,"
                            "game_waits_vectors,game_waits_pictures,game_waits_readback,game_waits_state,game_waits_full,vectors_wait,vectors_wait_full,"
                            "draw_readback,draw_readbacks,draw_acquire,draw_present,draw_submit,draw_drain,draw_poll,draw_finish,draw_write,draw_upscaler,draw_people,draw_shaders,"
                            "clock_step,stage,eased,shapes,people,hidden,x,y,z\n");
            std::fprintf(stderr, "[trace] writing to %s\n", folder().c_str());
            std::thread(watch_pc).detach();
        }
        return f;
    }();
    if (!out) return;
    static double before = 0, work0[3] = {};
    static std::uint64_t ns0[kParts] = {}, times0[kParts] = {}, waits0[2][5] = {}, shapes0 = 0;
    static std::uint32_t clock0 = 0;
    const double now = now_ms();
    double work[3];
    for (int i = 0; i < 3; ++i) {
        const double t = milliseconds(g_threads[i]);
        work[i] = t - work0[i], work0[i] = t;
    }
    std::fprintf(out, "%.2f,%llu,%.2f,%.2f,%.2f,%.0f,%.2f,%.2f,%.2f", now, number, now - before, handed_ms, paced_ms, sound_ms, work[0], work[1], work[2]);
    before = now;
    const auto wait = [&](int who, int what) {
        const double ms = static_cast<double>(waits[who][what] - waits0[who][what]) / 1e6;
        waits0[who][what] = waits[who][what];
        std::fprintf(out, ",%.2f", ms);
    };
    for (int what = 0; what < 5; ++what) wait(0, what);
    wait(1, 0), wait(1, 4);
    const auto part = [&](Part p, bool count = false) {
        const std::uint64_t v = g_ns[p].load(std::memory_order_relaxed), n = g_times[p].load(std::memory_order_relaxed);
        std::fprintf(out, ",%.2f", static_cast<double>(v - ns0[p]) / 1e6);
        if (count) std::fprintf(out, ",%llu", static_cast<unsigned long long>(n - times0[p]));
        ns0[p] = v, times0[p] = n;
    };
    part(kReadBack, true), part(kAcquire), part(kPresent), part(kSubmit), part(kDrain), part(kPoll), part(kFinish), part(kWrite), part(kUpscaler), part(kPeople), part(kShaders);
    // the game's own numbers (hidden.cpp and lighter.cpp say what they are)
    const std::uint32_t clock = ld32(0x00521438u), slots = ld32(0x00364AF0u - 0x7740u), people = ld32(0x00364AF0u - 0x78BCu);
    int drawn = 0, hid = 0;
    float at[3] = {};
    if (slots >= 0x00100000u && slots < 0x0FF00000u && people >= 0x00100000u && people < 0x0FF00000u) {
        for (std::uint32_t n = 0; n < 244; ++n) {
            const std::uint32_t word = ld32(slots + n * 0x3A0u + 0x398u);
            if ((word >> 16 & 0xFFu) != 1u || (word & 0xFFFFu) >= 244u) continue;
            ++drawn;
            hid += ld8(0x06006800u + (word & 0xFFFFu)) == 4;
        }
        for (std::uint32_t a = 0; a < 3; ++a) {
            const std::uint32_t v = ld32(people + 4 * a);
            __builtin_memcpy(&at[a], &v, 4);
            if (!std::isfinite(at[a])) at[a] = 0;
        }
    }
    std::fprintf(out, ",%u,%u,%u,%llu,%d,%d,%.0f,%.0f,%.0f\n", clock - clock0, ld32(0x00521214u), static_cast<unsigned>(lighter::eased()), static_cast<unsigned long long>(shapes - shapes0), drawn, hid, at[0], at[1], at[2]);
    clock0 = clock, shapes0 = shapes;
    if (number % 60 == 0) std::fflush(out);
}
#else
void thread(int) {}
void frame(unsigned long long) {}
void speed(unsigned long long, int) {}
void summary() {}
void line(unsigned long long, double, double, double, std::uint64_t, const std::uint64_t (&)[2][5]) {}
#endif

}  // namespace ps2::pace_log
