// Part of gpu.cpp, after fx.inl: the TAA of ANTI ALIASING.
//
// It gathers the picture over several frames. For that the scene is drawn a little to the side each frame, by less than a dot (up_shift), and
// every dot needs to know where it was in the frame before: for the scenery that follows from the camera, for people from their own triangles,
// found again in the frame before (people.inl). The gathering itself is fx.wgsl's `steady`.

bool g_up_people = false;              // the people are being drawn, and wanted
bool g_up_moving = false;              // the scene is drawn to the side
// The game draws every picture in one place (home). As the next one begins it copies it to where the console shows it.
std::uint32_t g_up_home = ~0u, g_up_fbw = 0, g_up_step = 0;
bool g_up_done = false;                // the scene is complete: what comes now is the HUD
int g_up_side[2] = {0, 0};             // how far to the side, in sixteenths of a dot of the console
std::uint64_t g_up_serial = 0;         // the frame of the last scene
bool g_up_split = false;               // two players' views in one picture: no TAA

bool up_wanted(const E::Values &on) { return !g_up_split && on[E::kEdges] == 2; }

// ---- drawing the scene to the side

// The next place within a dot: every one of them once, in an order that jumps about (Halton's numbers).
void up_next_side() {
    static std::vector<std::array<int, 2>> places;
    static std::uint32_t made_for = 0;
    if (made_for != g_scale) {
        made_for = g_scale;
        places.clear();
        const int n = 16 / static_cast<int>(g_scale);  // sixteenths a sample
        std::set<std::array<int, 2>> had;
        const auto halton = [](int i, int base) {
            double f = 1, r = 0;
            for (; i > 0; i /= base) f /= base, r += f * (i % base);
            return r;
        };
        for (int i = 1; i < 4096 && places.size() < static_cast<std::size_t>(std::min(n * n, 64)); ++i) {
            const std::array<int, 2> p{static_cast<int>(halton(i, 2) * n) - n / 2, static_cast<int>(halton(i, 3) * n) - n / 2};
            if (had.insert(p).second) places.push_back(p);
        }
    }
    const auto &p = places[++g_up_step % places.size()];
    g_up_side[0] = p[0], g_up_side[1] = p[1];
}

// draw() asks for every shape while the scene is drawn to the side. Flat pictures (the HUD, copies of the screen) stay where they are: false.
// (While a tape is written nothing is moved yet: how far is another matter for each of its pictures.)
[[gnu::noinline]] bool up_shift(const std::uint32_t *setup, std::uint32_t flags, int &ofx, int &ofy) {
    if (setup[1] != g_up_home) {
        if (g_up_done && (flags & 2u) && setup[12] == g_up_home) g_up_done = false;
        return false;
    }
    if (g_up_done || setup[2] != g_up_fbw) return false;
    const bool deep = (flags & 512u) && ((setup[7] >> 8) & 3u) >= 2u;  // tested against the depth of the scene
    if (!deep && ((flags & 2u) == 0 || (flags & 16u))) return false;
    if (g_writing) return true;
    ofx -= g_up_side[0];
    ofy -= g_up_side[1];
    return true;
}

// Part of effects(): the scene of a picture is complete.
void up_scene(FxRaw &r, bool other_view, bool whole) {
    static std::uint64_t split_seen = 0;
    if (other_view || !whole) split_seen = frame_count() + 1;
    g_up_split = split_seen && frame_count() + 1 - split_seen < 30;
    r.taa = up_wanted(r.on);
    r.lately = g_up_serial && frame_count() - g_up_serial <= 8;
    if (r.taa) {
        r.moved = g_up_moving && r.lately && !g_up_done && r.row[1] == g_up_home && r.row[2] == g_up_fbw;
        g_up_home = r.row[1], g_up_fbw = r.row[2];
        g_up_serial = frame_count();
        g_up_moving = true;
    } else {
        g_up_moving = false;
        g_up_home = ~0u;
    }
    g_up_done = true;
}
// What TAA and the helpers need for one picture of it. `way`: it is one of a tape.
void up_picture(FxJob &f, const FxRaw &r, const PeopleWay *way) {
    f.taa = r.taa;
    f.v[28][2] = f.on[E::kEdges] == 1 || (f.on[E::kEdges] == 2 && !f.taa) ? 1.0f : 0.0f;  // the quick smoothing (fx.wgsl, finish)
    bool fresh = false;
    if (f.taa) {
        fresh = !r.lately || !f.moved_on;
        f.v[45][0] = r.moved ? static_cast<float>(g_up_side[0]) / 16.0f * static_cast<float>(g_scale) : 0.0f;
        f.v[45][1] = r.moved ? static_cast<float>(g_up_side[1]) / 16.0f * static_cast<float>(g_scale) : 0.0f;
        f.v[45][2] = fresh ? 1.0f : 0.0f;
        up_next_side();
    }
    f.people = std::make_shared<PeopleWork>();
    PeopleWork &p = *f.people;
    std::memcpy(p.to_world, f.v[0], sizeof p.to_world);
    std::memcpy(p.was, f.v[4], sizeof p.was);
    std::copy_n(f.v[11], 3, p.eye);
    p.A = f.v[10][0], p.B = f.v[10][1];
    p.caster_z = r.caster_z;
    p.moves_wanted = f.taa && !fresh;
    if (way) p.now = r.people, p.way = *way;
    else people_done(p, f.taa);
    p.start();
}
