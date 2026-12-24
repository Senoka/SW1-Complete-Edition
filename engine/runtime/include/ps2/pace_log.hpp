// How long frames take, and which thread works how much of it (pace_log.cpp).
#pragma once

namespace ps2::pace_log {
bool on();
void thread(int which);                  // the calling thread is 0 the game's, 1 the vector units', 2 the drawing one
void frame(unsigned long long number);   // the game's thread, once a frame
}  // namespace ps2::pace_log
