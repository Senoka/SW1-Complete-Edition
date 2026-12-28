#pragma once

// Places of the game's program where the translation first asks a routine of the runner (runtime/src/people.cpp) that does the same work with
// the PC's own vector arithmetic: bit for bit the same results, the same count of cycles. A place is only taken when the code around it is the
// one the routine was written for (`words` instructions from `from` on, by their hash), so any other program, or a changed one, is translated
// as ever.

#include "elf.hpp"

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>

namespace recomp {

struct Native {
    std::uint32_t at;     // the label it stands at
    bool whole;           // true: does the rest of the function and returns to its caller, or answers false; false: goes ahead in a loop, which then runs on
    const char *name;     // people::<name>
    std::uint32_t from, words;
    std::uint64_t hash;
};

inline constexpr Native kNatives[] = {
    {0x001ECCF8u, false, "keep_apart", 0x001ECCF8u, 266u, 0x20E4E63142DAAF8Dull},
    {0x0023D060u, false, "turn_bones", 0x0023D050u, 28u, 0x78C9047D9F4022C2ull},
    {0x0023D0D0u, false, "turn_more_bones", 0x0023D0B8u, 30u, 0x580FD840B2B4E98Full},
    {0x0023DE80u, true, "place_bone", 0x0023DE80u, 102u, 0xD9383A176EF82332ull},
};

inline std::map<std::uint32_t, const Native *> natives_of(const Image &image) {
    std::map<std::uint32_t, const Native *> found;
    for (const Native &n : kNatives) {
        std::uint64_t h = 0xCBF29CE484222325ull;
        bool there = true;
        for (std::uint32_t k = 0; k < n.words && there; ++k) {
            const auto word = image.word(n.from + k * 4u);
            there = word.has_value();
            if (there) h = (h ^ *word) * 0x100000001B3ull;
        }
        if (there && h == n.hash) found[n.at] = &n;
        else if (there && image.word(n.from)) std::fprintf(stderr, "native %s: the code at 0x%08X is another one (%016llX)\n", n.name, n.from, static_cast<unsigned long long>(h));
    }
    return found;
}

}
