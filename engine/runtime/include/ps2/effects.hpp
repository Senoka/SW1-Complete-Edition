// The effects of the second GRAPHICS page: what there is, and how much of each. Everything starts at 0, the game's own picture.
#pragma once

#include <array>
#include <cstdint>

namespace ps2::effects {

enum Effect { kShadows, kLighting, kMetal, kSkin, kSun, kShade, kShafts, kClouds, kGlow, kFocus, kHaze, kWet, kWeather, kMotion, kColours, kGamma, kEdges, kSharpen, kCorners, kGrain, kFringe, kCount };

struct Row {
    const char *key;  // its line in keys.ini
    int last;         // 0 to this
};
inline constexpr Row kRows[kCount] = {{"shadows", 4}, {"lighting", 2}, {"metal", 2}, {"skin", 2}, {"sun_angle", 2}, {"depth_shade", 3}, {"sun_shafts", 2}, {"cloud_shadows", 2}, {"glow", 3}, {"focus_blur", 3}, {"haze", 2}, {"wet_ground", 2},
                                      {"weather", 6}, {"motion_blur", 2}, {"colours", 6}, {"gamma", 4}, {"smooth_edges", 2}, {"sharpen", 3}, {"dark_corners", 2}, {"film_grain", 2}, {"lens_fringe", 1}};

using Values = std::array<int, kCount>;

// Off, Low, Medium, High, Ultra. Weather and gamma are a matter of taste and of the screen: a preset leaves them as they are.
inline constexpr int kPresets = 5;
inline constexpr Values kPreset[kPresets] = {
    //sh li me sk su de sf cl gl fo ha we wt mo co ga ed sp cr gr fr
    {{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
    {{1, 1, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0}},
    {{2, 1, 1, 1, 1, 2, 1, 1, 1, 0, 1, 0, 0, 0, 1, 0, 1, 1, 1, 0, 0}},
    {{3, 2, 2, 2, 1, 2, 1, 1, 2, 1, 1, 1, 0, 1, 1, 0, 1, 2, 1, 0, 0}},
    {{4, 2, 2, 2, 1, 3, 2, 1, 2, 2, 1, 2, 0, 1, 1, 0, 1, 2, 1, 1, 0}}};
inline constexpr bool in_preset(int effect) { return effect != kWeather && effect != kGamma; }
int preset_of(const Values &values);  // -1: none of them

Values get();  // any thread
void set(const Values &values);
bool any();  // something is on: the drawing has work to do

// UPSCALING on the first page: 0 off, 1 FSR, 2 DLSS (upscale.inl); and the kinds this PC can do, a bit each, once it is known.
int upscaling();
void set_upscaling(int kind);
std::uint32_t upscalers();
void set_upscalers(std::uint32_t kinds);

// BUTTONS: whether the game shows an Xbox controller's (buttons.inl). The window says what is plugged in.
bool xbox_buttons();
void set_xbox_pad(bool on);

// The camera's packet in the game's drawing list: words of 32 bits, each a write to the GS register 0x7F, which the console does not have.
inline constexpr std::uint32_t kRegister = 0x7F, kTag = 0x4658;  // word | index << 32 | tag << 48
enum Place : std::uint32_t { kIndoors = 1, kRains = 2 };  // word kPlace
enum Word { kMatrix = 0, kTarget = 16, kView = 19, kFrame = 20, kFog = 21, kPlace = 23, kWords = 24, kPeopleBegin = 64, kPeopleEnd = 65 };

std::uint32_t mark(std::uint32_t kind);  // system call 0xA1 of the game's drawing routines (effects.cpp)

}  // namespace ps2::effects
