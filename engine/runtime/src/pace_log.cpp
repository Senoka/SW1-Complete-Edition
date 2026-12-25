// Where a frame's time goes. Two aids, both off unless asked for:
//
// PS2_WORK=1: every 100 frames a line with the milliseconds a frame took, and how long each of the three main threads worked in it.
// PS2_TRACE=<folder>: one line a frame in frames.csv there (what each thread did and waited for, how the game's own clock went, who was on the
// screen), and twice a second what the PC was busy with besides (pc.csv), with the graphics card's load, clock and watts where it is NVIDIA's.
//
// The threads' own times come from their cycle counters: they do not depend on what else runs on the PC, unlike the waits.
#include "ps2/pace_log.hpp"
#include "ps2/lighter.hpp"
#include "ps2/memory.hpp"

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

void frame(unsigned long long number) {
    thread(0);
    {
        static double was[3] = {};
        double busiest = 0;
        for (int i = 0; i < 3; ++i) {
            const double t = milliseconds(g_threads[i]);
            busiest = std::max(busiest, t - was[i]);
            was[i] = t;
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

void line(unsigned long long number, double handed_ms, double paced_ms, double sound_ms, std::uint64_t shapes, const std::uint64_t (&waits)[2][5]) {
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
void line(unsigned long long, double, double, double, std::uint64_t, const std::uint64_t (&)[2][5]) {}
#endif

}  // namespace ps2::pace_log
