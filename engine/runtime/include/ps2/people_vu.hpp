#pragma once

// What VU1 program 2E8B26F01C7A05BF asks at the head of its loop (recomp/vurecomp_gen.cpp, runtime/src/people_vu.cpp). Only the programs that are
// built into the game know it (PS2_PEOPLE_VU); one translated while playing does without.

#include "cpu.hpp"

#include <cstdint>

namespace ps2::people {
struct SkinNumbers {  // the program's integer registers there
    std::uint16_t i2, i3, i4, i5, i6, i7, i9, i10, i11, i13, i15;
};
bool skin(Vu0Regs &r, std::uint8_t *mem, SkinNumbers &n);
}  // namespace ps2::people

#define PS2_PEOPLE_VU 1
