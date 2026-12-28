#pragma once

#include <cstdint>

// FPS UNLOCK: more pictures than the 60 a second in which the game moves. The game itself is left alone. Everything it sends for a picture is
// kept (gs/between.inl), its parts are found again in the picture before, and it is drawn as often as the screen shows pictures, with every
// corner at its place between the two.
namespace ps2::between {

// The emulation thread, before it hands on a picture: when the frame that made it began (steady clock, ns), 0 if nobody keeps time.
void frame_started(std::uint64_t ns);

// The window thread, now and then: the screen. `follows`: the game's frame in ns when that is a
// whole number of refreshes, else 0. `timing` gives a recent refresh and the time between two, in ns of the steady clock.
struct Screen {
    double hz = 0;
    bool pretended = false;  // tests: pictures come in its time though they do not wait for it
    std::uint64_t follows = 0;
    bool (*timing)(std::uint64_t &vblank, std::uint64_t &period) = nullptr;
};
void screen(const Screen &s);

bool marks();                  // the camera has to go with every picture (effects.cpp)
float pictures();               // how many it draws for each frame of the game at the moment (1: only the game's own)
float extra_ms();              // what those besides the game's own cost the drawing thread, per frame of the game
int part();                      // drawing thread: the picture being shown is the game's own (0), or which of those before it (from 1)
float behind();                // drawing thread: how much of a frame the picture being drawn lies before the game's own (0 to 1)
int rate();                    // how many pictures a second it makes now; 0: only the game's own
int most(bool waits);          // and how many it may make on this screen; 60: nothing to gain

}  // namespace ps2::between
