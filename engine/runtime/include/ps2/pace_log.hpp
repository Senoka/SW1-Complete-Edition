// How long frames take, and which thread works how much of it (pace_log.cpp).
#pragma once

#include <chrono>
#include <cstdint>

namespace ps2::pace_log {
bool on();
bool tracing();                          // PS2_TRACE
void thread(int which);                  // the calling thread is 0 the game's, 1 the vector units', 2 the drawing one
void frame(unsigned long long number);   // the game's thread, once a frame

// What the drawing thread is held up by.
enum Part { kReadBack, kAcquire, kPresent, kSubmit, kDrain, kPoll, kFinish, kWrite, kUpscaler, kPeople, kShaders, kParts };
void add(Part part, std::uint64_t ns);
struct Span {
    Part part;
    bool active;
    std::chrono::steady_clock::time_point from;
    explicit Span(Part p, bool wanted = true) : part(p), active(wanted && tracing()) {
        if (active) from = std::chrono::steady_clock::now();
    }
    Span(const Span &) = delete;
    ~Span() {
        if (active) add(part, static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - from).count()));
    }
};

// The game's thread at the end of a frame: how long it waited for the pictures to be taken and for the clock, the sound that waits, all shapes
// drawn so far, and what the game's (0) and the vector units' thread (1) have waited for so far (gs/queue.hpp, Wait; ns).
void line(unsigned long long number, double handed_ms, double paced_ms, double sound_ms, std::uint64_t shapes, const std::uint64_t (&waits)[2][5]);
}  // namespace ps2::pace_log
