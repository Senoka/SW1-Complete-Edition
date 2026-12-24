// People completely behind a castle's walls are not drawn (hidden.cpp).
#pragma once

#include <cstdint>
#include <vector>

namespace ps2::hidden {

inline constexpr int kWide = 320, kHigh = 112;  // the map of the scenery: a value for two by two of the console's dots

struct Scene {
    std::uint32_t serial = 0;  // which picture: what before_people() gave for it
    float left = 0, top = 0;   // the console's offset
    std::vector<float> depth = std::vector<float>(static_cast<std::size_t>(kWide * kHigh));  // the console's z, the farthest of the four dots (more is nearer; 0: nothing there)
};

void hand_over(Scene &scene);  // the drawing thread: a picture's map has come back (gives an old one back to fill)

// The emulation thread, before the people are drawn. `camera`: where the matrix from the world to the console's dots is. Gives the picture's
// number, which goes to the drawing (effects.cpp), or 0 when no map is wanted.
std::uint32_t before_people(bool indoors, bool one_view, std::uint32_t camera);

}  // namespace ps2::hidden
