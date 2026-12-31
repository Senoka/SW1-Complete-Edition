// Part of host/window.cpp: FPS COUNTER (GRAPHICS). How many pictures the screen really gets a second, those between the game's own included, and in a battle how
// fast the game runs. Laid over the picture in the window as the quick menu is, so the game, its saves and saved pictures know nothing of it. The letters are the
// game's own (the sheet it sends to the graphics memory as it starts, gpu/buttons.inl); until it has come nothing is shown.
std::string g_counter_text;  // not empty while it is up

bool counter_draw(int window_width, int window_height, const std::string &text, quickmenu::Picture &out) {
    const std::uint8_t *const sheet = ps2::gs::gpu::game_letters();
    if (!sheet || text.empty()) return false;
    constexpr int kWide = 16, kHigh = 20, kSheet = 256, kRim = 1;
    // the sheet's sixteen steps: from the dark rim to the light middle, and how thick each is (of 128)
    static constexpr int kLight[16] = {0, 20, 20, 20, 20, 20, 24, 48, 66, 82, 100, 118, 144, 164, 181, 192}, kThick[16] = {0, 8, 17, 25, 34, 42, 51, 59, 68, 76, 85, 93, 102, 110, 119, 128};
    const auto dot = [&](int x, int y) { return x < 0 || y < 0 || x >= kSheet || y >= 240 ? 0 : sheet[(y * kSheet + x) / 2] >> (4 * (x & 1)) & 15; };
    struct Letter { int left, top, width, at; };
    std::vector<Letter> letters;
    int across = kRim;
    for (const char c : text) {
        if (c == ' ') { across += 7; continue; }
        const int n = c - 32, left = n % 16 * kWide, top = n / 16 * kHigh;
        int first = kWide, last = -1;
        for (int y = 0; y < kHigh; ++y)
            for (int x = 0; x < kWide; ++x)
                if (dot(left + x, top + y) >= 11) first = std::min(first, x), last = std::max(last, x);
        if (last < 0) continue;
        const int width = last - first + 1, room = c >= '0' && c <= '9' ? std::max(width, 10) : width;  // (all numbers as wide, or the line would tremble)
        letters.push_back({left + first - kRim, top, width + 2 * kRim, across - kRim + (room - width) / 2});
        across += room + 2;
    }
    const double size = std::max(0.6, window_height / 900.0);
    out.width = std::max(1, static_cast<int>(across * size + 0.999)), out.height = static_cast<int>(kHigh * size + 0.999);
    out.x = std::max(0, (window_width - out.width) / 2), out.y = std::max(0, window_height - out.height - window_height / 180);
    out.rgba.assign(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height), 0u);
    for (const Letter &l : letters)
        for (int y = 0; y < out.height; ++y)
            for (int x = std::max(0, static_cast<int>(l.at * size)); x < std::min(out.width, static_cast<int>((l.at + l.width) * size) + 1); ++x) {
                const double u = (x + 0.5) / size - 0.5 - l.at, v = (y + 0.5) / size - 0.5;
                const int i = static_cast<int>(std::floor(u)), j = static_cast<int>(std::floor(v));
                double thick = 0, light = 0;
                for (int b = 0; b < 2; ++b)
                    for (int a = 0; a < 2; ++a) {
                        const int p = i + a, q = j + b;
                        if (p < 0 || p >= l.width || q < 0 || q >= kHigh) continue;
                        const double part = (a ? u - i : 1 - u + i) * (b ? v - j : 1 - v + j);
                        const int s = dot(l.left + p, l.top + q);
                        thick += part * kThick[s], light += part * kThick[s] * kLight[s];
                    }
                if (thick < 1) continue;
                const std::uint32_t grey = static_cast<std::uint32_t>(std::min(255.0, light / thick * 1.25)), full = static_cast<std::uint32_t>(std::min(255.0, thick * 2));
                std::uint32_t &to = out.rgba[static_cast<std::size_t>(y) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(x)];
                if (full > to >> 24) to = grey | grey << 8 | grey << 16 | full << 24;
            }
    return true;
}
