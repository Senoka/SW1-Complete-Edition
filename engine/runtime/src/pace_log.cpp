// PS2_WORK=1: every 100 frames a line with the milliseconds a frame took, and how long each of the three main threads worked in it.
// The threads' own times do not depend on what else runs on the PC, so two builds can be compared by them.
#include "ps2/pace_log.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace ps2::pace_log {

bool on() {
    static const bool yes = std::getenv("PS2_WORK") != nullptr;
    return yes;
}

#ifdef _WIN32
namespace {
HANDLE g_threads[3] = {};
double milliseconds(HANDLE thread) {
    FILETIME a, b, kernel, user;
    if (!thread || !GetThreadTimes(thread, &a, &b, &kernel, &user)) return 0;
    const auto t = [](const FILETIME &f) { return static_cast<double>(static_cast<unsigned long long>(f.dwHighDateTime) << 32 | f.dwLowDateTime) / 1e4; };
    return t(kernel) + t(user);
}
}  // namespace

void thread(int which) {
    thread_local bool said = false;
    if (said || !on()) return;
    said = true;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_threads[which], 0, FALSE, DUPLICATE_SAME_ACCESS);
}

void frame(unsigned long long number) {
    if (!on()) return;
    thread(0);
    if (number % 100) return;
    static auto then = std::chrono::steady_clock::now();
    static double before[3] = {};
    static bool first = true;
    const auto now = std::chrono::steady_clock::now();
    double work[3];
    for (int i = 0; i < 3; ++i) {
        const double t = milliseconds(g_threads[i]);
        work[i] = (t - before[i]) / 100;
        before[i] = t;
    }
    if (!first) std::fprintf(stderr, "[pace] frame %llu: %.2f ms a frame; at work: game %.2f, vectors %.2f, drawing %.2f\n", number, std::chrono::duration<double, std::milli>(now - then).count() / 100, work[0], work[1], work[2]);
    first = false;
    then = now;
}
#else
void thread(int) {}
void frame(unsigned long long) {}
#endif

}  // namespace ps2::pace_log
