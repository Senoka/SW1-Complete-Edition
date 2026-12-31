// Part of gpu.cpp: the BUTTONS setting. The game sends one sheet of small pictures to the graphics memory as it starts: letters, numbers and
// the controller's buttons, which every prompt shows. For an Xbox controller the button pictures on it are changed on the way: circle,
// cross, triangle and square become B, A, Y and X, and L1, L2, R1 and R2 become LB, LT, RB and RT. The pictures are made from the game's own
// buttons, with these letters on them.

constexpr std::uint32_t kButtonsAt = 0x35A0u, kButtonsWide = 512, kButtonsHigh = 256;
constexpr std::uint64_t kButtonsKey = 0x953189F910E7F73Eull;
std::vector<std::uint8_t> g_buttons_sheet;  // as the game sent it
int g_buttons_shown = 0;                    // 1: the Xbox ones are in the graphics memory; -1: not known

const std::uint8_t *buttons_made(bool xbox) {
    if (!xbox) return g_buttons_sheet.data();
    static std::vector<std::uint8_t> made;
    made = g_buttons_sheet;
    const auto get = [&](int x, int y) { return made[static_cast<std::size_t>(y * 512 + x) / 2] >> (4 * (x & 1)) & 15; };
    const auto put = [&](int x, int y, int v) {
        std::uint8_t &b = made[static_cast<std::size_t>(y * 512 + x) / 2];
        b = static_cast<std::uint8_t>(x & 1 ? (b & 0x0F) | v << 4 : (b & 0xF0) | v);
    };
    // One letter: `ink` where the pattern says so, `rim` on the dots around it.
    const auto letter = [&](const char *const *rows, int count, int left, int top, int rim, int ink = 15) {
        const auto on = [&](int x, int y) { return y >= 0 && y < count && x >= 0 && x < static_cast<int>(std::strlen(rows[y])) && rows[y][x] == 'X'; };
        for (int y = -1; y <= count; ++y)
            for (int x = -1; x <= static_cast<int>(std::strlen(rows[0])); ++x) {
                if (on(x, y)) put(left + x, top + y, ink);
                else if (on(x - 1, y) || on(x + 1, y) || on(x, y - 1) || on(x, y + 1)) put(left + x, top + y, rim);
            }
    };
    static constexpr const char *kFaces[4][9] = {
        {"XXXXXX..", "XX...XX.", "XX...XX.", "XXXXXX..", "XXXXXXX.", "XX....XX", "XX....XX", "XX....XX", "XXXXXXX."},   // circle: B
        {"...XX...", "..XXXX..", "..X..X..", ".XX..XX.", ".XX..XX.", ".XXXXXX.", "XXXXXXXX", "XX....XX", "XX....XX"},   // cross: A
        {"XX....XX", "XXX..XXX", ".XX..XX.", "..XXXX..", "...XX...", "...XX...", "...XX...", "...XX...", "...XX..."},   // triangle: Y
        {"XX....XX", "XXX..XXX", ".XX..XX.", "..XXXX..", "...XX...", "..XXXX..", ".XX..XX.", "XXX..XXX", "XX....XX"}};  // square: X
    // The cross's button without its cross is the plain one: an even face, darker, so that the letter stands out.
    int face[18][20];
    for (int y = 0; y < 18; ++y)
        for (int x = 0; x < 20; ++x) {
            const int v = get(20 + x, 129 + y);
            const double dx = (x - 9.5) / 8.6, dy = (y - 6.0) / 6.0;
            face[y][x] = dx * dx + dy * dy < 1.0 ? 6 : v;
        }
    // Each of the four has a colour table of its own (0x3F01 to 0x3F04), where some entries are grey and others have the colour of its sign: how light
    // each grey one is, -1 for the others. The face is put into the greys of the table it is shown with.
    static constexpr int kGrey[4][16] = {
        {0, 1, 4, 7, 24, 45, 57, 71, 87, 93, -1, -1, 131, -1, -1, 149},    // circle
        {0, 1, 4, 4, 10, 24, 45, 58, 71, 81, 90, 99, 113, -1, -1, 149},    // cross (its last one is made grey: buttons_table)
        {0, 1, 3, 8, 23, 43, 58, 74, 90, 98, -1, -1, 130, -1, 149, -1},    // triangle
        {0, 1, 4, 4, 11, 29, 47, 69, 81, 88, 104, -1, -1, 129, -1, 149}};  // square
    for (int n = 0; n < 4; ++n) {
        const auto grey = [&](int light) {
            int best = 0;
            for (int i = 1; i < 16; ++i)
                if (kGrey[n][i] >= 0 && std::abs(kGrey[n][i] - light) < std::abs(kGrey[n][best] - light)) best = i;
            return best;
        };
        for (int y = 0; y < 17; ++y)
            for (int x = 0; x < 20; ++x) {
                const int v = face[y][x], light = kGrey[1][v] < 0 ? 122 : v == 15 ? 131 : kGrey[1][v];
                put(20 * n + x, 129 + y, v ? grey(light) : 0);
            }
        letter(kFaces[n], 9, 20 * n + 6, 131, 2, grey(149));
    }
    static constexpr const char *kB[] = {"XXXX..", "X...X.", "X...X.", "X...X.", "X...X.", "XXXX..", "X...X.", "X....X", "X....X", "X....X", "X...XX", "XXXXX."};
    static constexpr const char *kT[] = {"XXXXXXX", "...X...", "...X...", "...X...", "...X...", "...X...", "...X...", "...X...", "...X...", "...X...", "...X...", "...X..."};
    struct Shoulder {
        int x, y;
        bool trigger;
    };
    for (const Shoulder &s : {Shoulder{80, 128, false}, Shoulder{100, 128, true}, Shoulder{0, 148, false}, Shoulder{20, 148, true}}) {
        // The number goes: the face is as light as it is just above it.
        for (int y = 2; y <= 14; ++y)
            for (int x = s.y == 128 ? 10 : 11; x <= 17; ++x) put(s.x + x, s.y + y, y < 3 ? 8 : 6);
        letter(s.trigger ? kT : kB, 12, s.x + 11, s.y + 2, 2);
    }
    return made.data();
}

// The cross's colour table has no light grey, only light blue: for an A its last entry becomes one.
constexpr std::uint32_t kCrossTable = 0x3F02u;
constexpr std::uint32_t kCrossLast = 0x00DA9795u;
std::uint32_t g_cross_table[16] = {};  // as the game sent it, all 0: not yet

const std::uint8_t *buttons_table(const std::uint8_t *bytes, std::size_t size) {
    if (size != 64 || g_image.done) return bytes;
    std::uint32_t sent[16];
    std::memcpy(sent, bytes, 64);
    if ((sent[15] & 0xFFFFFFu) != kCrossLast || (sent[1] & 0xFFFFFFu) != 0x010101u) return bytes;
    std::memcpy(g_cross_table, sent, 64);
    static std::uint32_t made[16];
    std::memcpy(made, sent, 64);
    if (ps2::effects::xbox_buttons()) made[15] = (made[15] & 0xFF000000u) | 0x959595u;
    return reinterpret_cast<const std::uint8_t *>(made);
}

// queue_upload() asks for every picture that goes where the sheet lies: the bytes to send instead.
const std::uint8_t *buttons_upload(const std::uint8_t *bytes, std::size_t size) {
    if (size < kButtonsWide * kButtonsHigh / 2 || g_image.done) return bytes;
    if (g_buttons_sheet.empty() && content_key(bytes, kButtonsWide * kButtonsHigh / 2) == kButtonsKey) g_buttons_sheet.assign(bytes, bytes + kButtonsWide * kButtonsHigh / 2);
    else if (g_buttons_sheet.empty() || std::memcmp(bytes, g_buttons_sheet.data(), g_buttons_sheet.size()) != 0) return bytes;
    g_buttons_shown = ps2::effects::xbox_buttons();
    return buttons_made(g_buttons_shown != 0);
}

// The letters of the game's texts, sent once as it starts: kept for FPS COUNTER (host/counter.inl, on the window's thread; they never change once they are there).
std::vector<std::uint8_t> g_letters;
std::atomic<bool> g_letters_there{false};
void letters_seen(const std::uint8_t *bytes, std::size_t size) {
    constexpr std::size_t kBytes = 256 * 240 / 2;
    if (g_letters_there.load(std::memory_order_relaxed) || size < kBytes || g_image.done) return;
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < kBytes; ++i) sum += bytes[i];
    if (sum != 1463320u) return;  // another picture of that size
    g_letters.assign(bytes, bytes + kBytes);
    g_letters_there.store(true, std::memory_order_release);
}

// Once a picture: the setting or the controller has changed, so the sheet goes in anew.
void buttons_refresh() {
    if (g_buttons_sheet.empty() || g_buttons_shown == static_cast<int>(ps2::effects::xbox_buttons()) || g_image.active) return;
    static State s;
    s.bitbltbuf = static_cast<std::uint64_t>(kButtonsAt) << 32 | static_cast<std::uint64_t>(kButtonsWide / 64) << 48 | static_cast<std::uint64_t>(PSMT4) << 56;
    s.trxpos = 0;
    s.trxreg = kButtonsWide | static_cast<std::uint64_t>(kButtonsHigh) << 32;
    const std::vector<std::uint8_t> sheet = g_buttons_sheet;
    image_begin(s);
    queue_upload(sheet.data(), sheet.size(), 0);
    finish_image_if_done();
    if (!g_cross_table[15]) return;
    s.bitbltbuf = static_cast<std::uint64_t>(kCrossTable) << 32 | static_cast<std::uint64_t>(1) << 48 | static_cast<std::uint64_t>(PSMCT32) << 56;
    s.trxreg = 8u | static_cast<std::uint64_t>(2) << 32;
    std::uint32_t table[16];
    std::memcpy(table, g_cross_table, 64);
    image_begin(s);
    queue_upload(reinterpret_cast<const std::uint8_t *>(table), 64, 0);
    finish_image_if_done();
}
