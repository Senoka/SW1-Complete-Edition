// TROOP DETAIL: people far off are drawn with fewer triangles (lighter.cpp).
#pragma once

#include <cstdint>

namespace ps2::lighter {

int detail();  // 0 the game's own, everybody in full; 1 high, 2 medium, 3 low
void set_detail(int kind);
// When the PC cannot keep up with a crowd, a lower detail than chosen is used until it can. `busiest`: what the most used of the three threads
// worked for the last frame, in ms (pace_log.cpp, every frame).
void load(double busiest);
int eased();  // the detail in force for that reason; 0: none

// The game's thread, before and after it lists the people of a view for drawing. `camera`: where its matrix to the screen is (0: none).
void before_people(std::uint32_t camera);
void after_people();

}  // namespace ps2::lighter
