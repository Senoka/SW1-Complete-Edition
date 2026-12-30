// Part of gs.cpp, before render_pending: FPS UNLOCK (ps2/between.hpp).
//
// The drawing thread gets the game's work as messages, "present" after each picture. With FPS UNLOCK they are not worked off as they come but kept
// (Take). When a picture is whole, each strip of it is looked for in the picture before: same texture, same number of corners, same places on the
// texture, nearest to where the camera's own movement would have put it. The camera of both pictures comes with the drawing (effects.cpp, mark), so
// what is not found again is taken to stand still in the world. Then the picture is drawn once for each moment the screen wants, the corners put
// between the two on the way (as x w, y w, z w, w, so it is a straight way through the world, not over the screen).
//
// Its shapes are built only once (gpu/tape.inl): they and all that was handed to the card with them stay there, and for each moment the card itself puts the
// corners in their places and draws. A further picture costs this thread 0.2 to 0.6 ms that way instead of 5 to 7. What the tape cannot take
// (runs of tests, a frame that reads the picture memory) is worked off again for each picture, as before.
//
// All that comes after (batches, effects, the game's own copies of the picture) sees ordinary pictures. What has to be done at once (the
// game reads the picture memory, a state is saved) ends it for that frame: what is kept is worked off, the rest goes the old way.

}  // namespace ps2::gs

namespace ps2::between {
namespace {
std::atomic<std::uint64_t> g_started{0};
std::mutex g_screen_mutex;
Screen g_screen;
int g_part = 0;
float g_behind = 0;
std::atomic<int> g_rate{0};
std::atomic<float> g_extra{0.0f};
std::atomic<float> g_pictures{1.0f};
constexpr double kStep = 1001.0 / 60000.0 * 1e9;  // the game's frame in ns
}  // namespace
void frame_started(std::uint64_t ns) { g_started.store(ns, std::memory_order_relaxed); }
void screen(const Screen &s) {
    const std::lock_guard<std::mutex> hold(g_screen_mutex);
    g_screen = s;
}
int part() { return g_part; }
float behind() { return g_behind; }
float extra_ms() { return g_extra.load(std::memory_order_relaxed); }
float pictures() { return g_pictures.load(std::memory_order_relaxed); }
int rate() { return g_rate.load(std::memory_order_relaxed); }
bool marks() {
    static const bool always = !os::env("PS2_BETWEEN").empty();
    return always || graphics_settings().fps_unlock;
}
int most(bool waits) {
    const std::lock_guard<std::mutex> hold(g_screen_mutex);
    const int asked = graphics_settings().fps_unlock, limit = asked > 60 ? asked : 360;
    if (!waits && !g_screen.pretended) return std::min(limit, 240);
    return g_screen.hz > 66.0 ? std::min(limit, static_cast<int>(g_screen.hz + 0.5)) : 60;
}
}  // namespace ps2::between

namespace ps2::gs {
namespace tween {

std::uint64_t now_ns() { return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }

// ---- what a tag's data look like: where in one round of its registers the corners are
struct Layout {
    std::uint64_t regs = 0;
    std::uint32_t nreg = 0, flg = 0;
    std::uint32_t bytes = 0;  // of one round
    bool good = false, only_writes = false;  // only_writes: A+D and nothing else
    int corners = 0;
    struct Place { std::int16_t xyz, st, uv; bool fog; } at[8];
    int prim = -1, tex = -1, colour = -1, writes[4], n_writes = 0;  // where PRIM and TEX0 are, in a round; A+D
};
const Layout &layout_of(std::uint32_t flg, std::uint32_t nreg, std::uint64_t regs) {
    static std::vector<std::unique_ptr<Layout>> known;
    static const Layout *last = nullptr;
    if (nreg < 16) regs &= (1ull << (4 * nreg)) - 1;
    const auto same = [&](const Layout &l) { return l.regs == regs && l.nreg == nreg && l.flg == flg; };
    if (last && same(*last)) return *last;
    for (const auto &l : known)
        if (same(*l)) return *(last = l.get());
    auto l = std::make_unique<Layout>();
    l->regs = regs, l->nreg = nreg, l->flg = flg;
    const int size = flg ? 8 : 16;
    l->bytes = nreg * static_cast<std::uint32_t>(size);
    int st = -1, uv = -1, writes = 0;
    bool good = true;
    for (std::uint32_t r = 0; r < nreg; ++r) {
        const std::uint32_t d = static_cast<std::uint32_t>(regs >> (4 * r)) & 15u;
        const auto here = static_cast<std::int16_t>(static_cast<int>(r) * size);
        if (d == 0) l->prim = here;
        else if (d == 1) { if (l->colour < 0) l->colour = here; }
        else if (d == 2) st = here, good &= flg == 0;
        else if (d == 3) uv = here;
        else if (d == 6 || d == 7) l->tex = here;
        else if (d == 14) { ++writes; if (l->n_writes < 4) l->writes[l->n_writes++] = here; }
        else if (d == 4 || d == 5 || d == 12 || d == 13) {
            if (l->corners == 8) good = false;
            else l->at[l->corners++] = {here, static_cast<std::int16_t>(st), static_cast<std::int16_t>(uv), d == 4 || d == 12};
        }
    }
    l->only_writes = flg == 0 && writes == static_cast<int>(nreg);
    l->good = good && l->corners > 0;
    known.push_back(std::move(l));
    return *(last = known.back().get());
}

// ---- a picture's work
#ifdef PS2_GPU
using Corner = gpu::TapeCorner;
#else
struct Corner {
    std::uint32_t x, y, z;
    float s, t, w, q;
};
#endif
using Four = float __attribute__((vector_size(16)));
struct Strip {
    std::uint32_t at, corners, first;  // its data in `bytes`; how many corners; its first in `corner`
    const Layout *shape;
    std::uint32_t tex, prim;
    std::uint32_t colour;              // of the corner in the middle
    std::int32_t next;                 // the next with the same key
    std::int32_t camera;               // which of the picture's cameras saw it, -1: none (texts, gauges)
    std::uint8_t zone;                 // 0 scenery, 1 people, 2 what comes after them
    std::uint8_t moves;                // 0 stays as it is, 1 goes from `from`
    bool textured, depth;              // has places on a texture; has a w
    bool tile;                         // one rectangle of a texture: a spark, a glow, smoke, a sign. Many of them look the same
    bool taken;                        // has been found again already
    float went[2];                     // from its place in the picture before, dots
};
struct Camera {
    std::uint32_t at[effects::kWords] = {};
    float m[16] = {}, target[3] = {};
    std::uint32_t view = 0, strips_to = 0;
    bool good = false;                 // the picture before had it too, and it is the same shot
    double far_z = 0, near_z = 0;      // (a depth value less the first, times the second: how many dots a part of somebody there may go in a frame)
    double back[16] = {};              // from a place in this picture to the one in the picture before
    float m_before[16] = {}, target_before[3] = {};
};
struct Message { std::uint32_t type, bytes, arg0, arg1; std::size_t at; };

// The game draws at kBack; the first thing of the next picture is a copy of that to 0, which is what the screen shows.
constexpr std::uint32_t kBack = 0x8C0, kPicture = kBack * 256;  // blocks; bytes

struct Take {
    std::unique_ptr<std::uint8_t[]> bytes;
    std::size_t used = 0, room = 0;
    std::vector<Message> messages;
    std::vector<Strip> strips;
    std::vector<Corner> corners;
    std::vector<Four> from;            // x w, y w, z w, w in the picture before
    std::vector<Camera> cameras;
    struct Begin { std::uint32_t at, number; };
    std::vector<Begin> begins;         // where the people begin: words that tell hidden.inl the number of the picture
    std::vector<std::int32_t> head;
    DisplayRegs regs{};
    std::uint32_t number = 0;
    std::uint64_t started = 0, arrived = 0, planned = 0;
    bool once = false;                 // holds something that can be done only once
    bool placed = false;               // the corners in `bytes` are not the game's own at the moment
    bool looks_back = false;           // lays the picture before over itself (the flash of a musou, blurs)

    void clear() {
        used = 0;
        messages.clear(), strips.clear(), corners.clear(), cameras.clear(), begins.clear();
        once = placed = looks_back = false;
        number = 0, started = arrived = 0;
    }
    std::size_t keep(const std::uint8_t *data, std::size_t n) {
        const std::size_t need = used + ((n + 15) & ~std::size_t{15});
        if (need > room) {
            const std::size_t more = std::max(need + need / 2, std::size_t{4} << 20);
            std::unique_ptr<std::uint8_t[]> bigger(new std::uint8_t[more]);
            if (used) std::memcpy(bigger.get(), bytes.get(), used);
            bytes = std::move(bigger), room = more;
        }
        const std::size_t at = used;
        if (n) std::memcpy(bytes.get() + at, data, n);
        used = need;
        return at;
    }
};

constexpr std::uint32_t kHeads = 1u << 12;
std::uint32_t key_of(const Strip &s) {
    std::uint32_t h = s.tex * 0x9E3779B1u;
    h = (h ^ s.corners ^ s.prim << 12) * 0x85EBCA77u;
    h = (h ^ static_cast<std::uint32_t>(s.shape->regs) ^ s.shape->flg << 7) * 0xC2B2AE3Du;
    return (h ^ h >> 15) & (kHeads - 1);
}
bool alike(const Strip &a, const Strip &b) { return a.tex == b.tex && a.corners == b.corners && a.prim == b.prim && a.shape == b.shape; }

// ---- reading along: the strips, the cameras
struct Reader { std::uint32_t left = 0; const Layout *shape = nullptr; } g_readers[4];
std::uint32_t g_tex[2] = {};
std::uint32_t g_word_at[effects::kWords];

template <class T> T load(const void *p) { T v; std::memcpy(&v, p, sizeof v); return v; }
template <class T> void store(void *p, T v) { std::memcpy(p, &v, sizeof v); }

std::uint32_t tex_of(std::uint64_t tex0) { return (static_cast<std::uint32_t>(tex0) & 0x3FFFu) | (static_cast<std::uint32_t>(tex0 >> 37) & 0x3FFFu) << 14; }

void write_seen(Take &k, const std::uint8_t *q, std::uint32_t at) {
    const std::uint32_t reg = load<std::uint32_t>(q + 8) & 0xFFu;
    const std::uint64_t value = load<std::uint64_t>(q);
    if (reg == 0x06 || reg == 0x07) g_tex[reg - 6] = tex_of(value);
    else if (reg == 0x53 && (value & 3u) == 1) k.once = true;  // the game reads the picture memory
    else if (reg == effects::kRegister && value >> 48 == effects::kTag) {
        const std::uint32_t i = static_cast<std::uint32_t>(value >> 32) & 0xFFFFu;
        if (i == effects::kPeopleBegin) k.begins.push_back({at, static_cast<std::uint32_t>(value)});
        if (i < effects::kWords) g_word_at[i] = at;
        if (i + 1 == effects::kWords) {
            Camera c;
            for (std::uint32_t j = 0; j < effects::kWords; ++j) c.at[j] = g_word_at[j];
            const auto word = [&](std::uint32_t j) { return k.bytes.get() + c.at[j]; };
            for (int j = 0; j < 16; ++j) c.m[j] = load<float>(word(effects::kMatrix + static_cast<std::uint32_t>(j)));
            for (int j = 0; j < 3; ++j) c.target[j] = load<float>(word(effects::kTarget + static_cast<std::uint32_t>(j)));
            c.view = load<std::uint32_t>(word(effects::kView));
            c.strips_to = static_cast<std::uint32_t>(k.strips.size());
            k.cameras.push_back(c);
        }
    }
}

void strip_seen(Take &k, const Layout &l, std::uint32_t at, std::uint32_t rounds, std::uint32_t prim) {
    const std::uint8_t *const base = k.bytes.get() + at;
    if (l.prim >= 0) prim = load<std::uint32_t>(base + l.prim) & 0x7FFu;
    std::uint32_t tex = g_tex[prim >> 9 & 1u];
    if (l.tex >= 0) tex = tex_of(load<std::uint64_t>(base + l.tex));
    for (int i = 0; i < l.n_writes; ++i)
        if (const std::uint32_t reg = load<std::uint32_t>(base + l.writes[i] + 8) & 0xFFu; reg == 6 || reg == 7) tex = g_tex[reg - 6] = tex_of(load<std::uint64_t>(base + l.writes[i]));
    Strip s{};
    s.at = at, s.corners = rounds * static_cast<std::uint32_t>(l.corners), s.first = static_cast<std::uint32_t>(k.corners.size());
    s.shape = &l, s.tex = prim & 0x10u ? tex : 0u, s.prim = prim;
    s.zone = k.begins.size() > k.cameras.size();
    const bool by_st = l.at[0].st >= 0 && !(prim & 0x100u), by_uv = !by_st && l.at[0].uv >= 0;
    s.textured = (prim & 0x10u) && (by_st || by_uv), s.depth = by_st;
    if (s.textured && (s.tex & 0x3FFFu) < kBack) k.looks_back = true;
    k.corners.resize(k.corners.size() + s.corners);
    Corner *c = k.corners.data() + s.first;
    for (std::uint32_t r = 0; r < rounds; ++r) {
        const std::uint8_t *const p = base + static_cast<std::size_t>(r) * l.bytes;
        for (int i = 0; i < l.corners; ++i, ++c) {
            const Layout::Place &w = l.at[i];
            if (l.flg == 0) {
                c->x = load<std::uint32_t>(p + w.xyz) & 0xFFFFu, c->y = load<std::uint32_t>(p + w.xyz + 4) & 0xFFFFu, c->z = load<std::uint32_t>(p + w.xyz + 8);
                if (w.fog) c->z = c->z >> 4 & 0xFFFFFFu;
            } else {
                const std::uint64_t v = load<std::uint64_t>(p + w.xyz);
                c->x = static_cast<std::uint32_t>(v) & 0xFFFFu, c->y = static_cast<std::uint32_t>(v >> 16) & 0xFFFFu, c->z = static_cast<std::uint32_t>(v >> 32);
                if (w.fog) c->z &= 0xFFFFFFu;
            }
            c->w = c->q = 1.0f, c->s = c->t = 0.0f;
            if (by_st) {
                const float q = c->q = load<float>(p + w.st + 8);
                c->s = load<float>(p + w.st), c->t = load<float>(p + w.st + 4);
                c->w = q > 1e-20f && q < 1e20f ? 1.0f / q : 0.0f;  // 0: behind the camera, or nothing sensible
            } else if (by_uv) {
                c->s = static_cast<float>(load<std::uint32_t>(p + w.uv) & 0xFFFFu), c->t = static_cast<float>(l.flg == 0 ? load<std::uint32_t>(p + w.uv + 4) & 0xFFFFu : load<std::uint32_t>(p + w.uv) >> 16);
            }
        }
    }
    if (l.colour >= 0) {
        const std::uint8_t *const p = base + static_cast<std::size_t>(rounds / 2) * l.bytes + l.colour;
        s.colour = l.flg ? load<std::uint32_t>(p) : p[0] | p[4] << 8 | p[8] << 16 | static_cast<std::uint32_t>(p[12]) << 24;
    }
    if (s.textured && (s.corners == 4 || s.corners == 2)) {  // each corner in a corner of a rectangle of the texture
        const Corner *const f = k.corners.data() + s.first;
        float lo[2] = {1e30f, 1e30f}, hi[2] = {-1e30f, -1e30f};
        for (std::uint32_t i = 0; i < s.corners; ++i)
            for (int a = 0; a < 2; ++a) {
                const float v = (a ? f[i].t : f[i].s) * f[i].w;
                lo[a] = std::min(lo[a], v), hi[a] = std::max(hi[a], v);
            }
        s.tile = true;
        for (std::uint32_t i = 0; i < s.corners && s.tile; ++i)
            for (int a = 0; a < 2; ++a) {
                const float v = (a ? f[i].t : f[i].s) * f[i].w, e = (hi[a] - lo[a]) * 0.02f;
                if (v > lo[a] + e && v < hi[a] - e) s.tile = false;
            }
    }
    k.strips.push_back(s);
}

void read_along(Take &k, std::uint32_t path, std::size_t at, std::uint32_t qwc) {
    if (path & ~3u) {
        k.once = true;  // the bytes of a depth picture sent back (a ticket), or a packet cut off
        g_readers[path & 3u].left = 0;
        return;
    }
    Reader &r = g_readers[path];
    for (std::uint32_t i = 0; i < qwc;) {
        const std::uint8_t *const p = k.bytes.get() + at + static_cast<std::size_t>(i) * 16;
        if (!r.left) {
            const std::uint64_t tag = load<std::uint64_t>(p);
            const std::uint32_t loops = static_cast<std::uint32_t>(tag) & 0x7FFFu, flg = static_cast<std::uint32_t>(tag >> 58) & 3u, nreg = (static_cast<std::uint32_t>(tag >> 60) & 15u) ? static_cast<std::uint32_t>(tag >> 60) & 15u : 16u;
            const std::uint32_t prim = (tag >> 46 & 1u) && flg == 0 ? static_cast<std::uint32_t>(tag >> 47) & 0x7FFu : 0u;
            ++i;
            r.left = flg == 0 ? loops * nreg : flg == 1 ? (loops * nreg + 1) / 2 : loops;
            r.shape = nullptr;
            if (!r.left || flg >= 2) continue;
            const Layout &l = layout_of(flg, nreg, load<std::uint64_t>(p + 8));
            if (l.only_writes) r.shape = &l;
            else if (l.good && i + r.left <= qwc) strip_seen(k, l, static_cast<std::uint32_t>(at + static_cast<std::size_t>(i) * 16), loops, prim);
            continue;
        }
        const std::uint32_t n = std::min(r.left, qwc - i);
        if (r.shape)
            for (std::uint32_t j = 0; j < n; ++j) write_seen(k, p + static_cast<std::size_t>(j) * 16, static_cast<std::uint32_t>(at + static_cast<std::size_t>(i + j) * 16));
        i += n, r.left -= n;
    }
}

void whole(Take &k) {  // its last message has come
    std::uint32_t c = 0;
    k.head.assign(kHeads, -1);
    for (std::uint32_t i = static_cast<std::uint32_t>(k.strips.size()); i-- > 0;) {
        Strip &s = k.strips[i];
        const std::uint32_t h = key_of(s);
        s.next = k.head[h], k.head[h] = static_cast<std::int32_t>(i);
    }
    for (std::uint32_t i = 0; i < k.strips.size(); ++i) {
        while (c < k.cameras.size() && i >= k.cameras[c].strips_to) ++c;
        k.strips[i].camera = c < k.cameras.size() ? static_cast<std::int32_t>(c) : -1;
    }
}

// ---- the picture before
bool turned(const double *m, double *out) {  // the inverse of 4 x 4
    double a[4][8];
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) a[i][j] = m[i * 4 + j], a[i][j + 4] = i == j;
    for (int c = 0; c < 4; ++c) {
        int best = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r][c]) > std::fabs(a[best][c])) best = r;
        if (!(std::fabs(a[best][c]) > 1e-12)) return false;
        if (best != c) std::swap(a[best], a[c]);
        const double k = 1.0 / a[c][c];
        for (double &x : a[c]) x *= k;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int j = 0; j < 8; ++j) a[r][j] -= f * a[c][j];
        }
    }
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j) out[i * 4 + j] = a[i][j + 4];
    return true;
}

constexpr double kReach = 3e5;  // how far a part of somebody may go in a frame, times its distance (a spear's point: 300 dots on the screen at 1000)

void compare_cameras(Take &now, const Take &before) {
    for (Camera &c : now.cameras) {
        const Camera *was = nullptr;
        for (const Camera &b : before.cameras)
            if (b.view == c.view) was = &b;
        if (!was) continue;
        double m[16], n[16], im[16], in[16];
        for (int i = 0; i < 16; ++i) m[i] = c.m[i], n[i] = was->m[i];
        const auto length = [](const double *a) { return std::sqrt(a[3] * a[3] + a[7] * a[7] + a[11] * a[11]); };
        const double lm = length(m), ln = length(n);
        if (!std::isfinite(lm) || !std::isfinite(ln) || lm < 1e-6 || ln < 1e-6 || !turned(m, im) || !turned(n, in)) continue;
        const auto eye = [](const double *a, const double *i, double l, double *e) {  // where x, y and w are nothing (fx.inl)
            const double A = (a[2] * a[3] + a[6] * a[7] + a[10] * a[11]) / (l * l), B = a[14] - A * a[15];
            for (int j = 0; j < 3; ++j) e[j] = i[8 + j] * B;
        };
        double e[3], f[3];
        eye(m, im, lm, e), eye(n, in, ln, f);
        const double far = (e[0] - f[0]) * (e[0] - f[0]) + (e[1] - f[1]) * (e[1] - f[1]) + (e[2] - f[2]) * (e[2] - f[2]);
        const double same_way = (m[3] * n[3] + m[7] * n[7] + m[11] * n[11]) / (lm * ln);
        if (!(far < 300.0 * 300.0) || !(same_way > 0.9)) continue;  // a cut to another shot
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) {
                double sum = 0;
                for (int k = 0; k < 4; ++k) sum += im[i * 4 + k] * n[k * 4 + j];
                c.back[i * 4 + j] = sum;
            }
        c.far_z = (m[2] * m[3] + m[6] * m[7] + m[10] * m[11]) / (lm * lm);
        if (const double b = m[14] - c.far_z * m[15]; std::fabs(b) > 1) c.near_z = kReach / b;
        std::memcpy(c.m_before, was->m, sizeof c.m_before);
        std::memcpy(c.target_before, was->target, sizeof c.target_before);
        c.good = true;
    }
}

Four full(const Corner &c) { return Four{static_cast<float>(c.x) * 0.0625f * c.w, static_cast<float>(c.y) * 0.0625f * c.w, static_cast<float>(c.z) * c.w, c.w}; }
Four go_back(const double *m, const Corner &c) {
    const double w = c.w, x = c.x * 0.0625 * w, y = c.y * 0.0625 * w, z = static_cast<double>(c.z) * w;
    return Four{static_cast<float>(x * m[0] + y * m[4] + z * m[8] + w * m[12]), static_cast<float>(x * m[1] + y * m[5] + z * m[9] + w * m[13]),
                static_cast<float>(x * m[2] + y * m[6] + z * m[10] + w * m[14]), static_cast<float>(x * m[3] + y * m[7] + z * m[11] + w * m[15])};
}

struct Found { std::uint32_t again = 0, in_order = 0, stand = 0, lost = 0, still = 0; double ms = 0; };

bool same_hue(std::uint32_t a, std::uint32_t b) {  // white and blue are not; brighter and darker are
    float c[3], d[3], m = 1, n = 1;
    for (int i = 0; i < 3; ++i) c[i] = static_cast<float>(a >> (8 * i) & 255u), d[i] = static_cast<float>(b >> (8 * i) & 255u), m = std::max(m, c[i]), n = std::max(n, d[i]);
    if (m < 24 || n < 24) return true;
    for (int i = 0; i < 3; ++i)
        if (std::fabs(c[i] / m - d[i] / n) > 0.3f) return false;
    return true;
}

// How far strip `b` of the picture before is from where the camera alone would have strip `s`; over 1e8: it is another one.
float apart(const Take &now, const Strip &s, const Take &before, const Strip &b, const Camera *cam, const Four *guess, const std::uint32_t *probe, int probes) {
    if (b.taken || !alike(s, b)) return 1e9f;
    const Corner *const c = now.corners.data() + s.first, *const d = before.corners.data() + b.first;
    float far = 0, off[3][2] = {};
    for (int i = 0; i < probes; ++i) {
        const Corner &p = c[probe[i]], &q = d[probe[i]];
        if (s.textured) {
            const float u = p.s * p.w, v = p.t * p.w, du = std::fabs(u - q.s * q.w), dv = std::fabs(v - q.t * q.w);
            if (!(du < 1e-3f * (1.0f + std::fabs(u))) || !(dv < 1e-3f * (1.0f + std::fabs(v)))) return 1e9f;
        }
        const float x = static_cast<float>(q.x) * 0.0625f, y = static_cast<float>(q.y) * 0.0625f;
        const float gx = cam ? guess[i][0] : static_cast<float>(p.x) * 0.0625f, gy = cam ? guess[i][1] : static_cast<float>(p.y) * 0.0625f;
        far = std::max(far, std::max(std::fabs(x - gx), std::fabs(y - gy)));
        off[i][0] = x - gx, off[i][1] = y - gy;
    }
    if (far > 15.0f && !same_hue(s.colour, b.colour)) return 1e9f;
    if (s.tile && far > 0.5f) {  // it may drift, not become another one: about as large and as far away as it was
        float size = 0, change = 0;
        for (int i = 1; i < probes; ++i)
            for (int a = 0; a < 2; ++a) {
                const auto at = [&](const Corner *q, int j) { return static_cast<float>(a ? q[probe[j]].y : q[probe[j]].x) * 0.0625f; };
                size = std::max(size, std::max(std::fabs(at(c, i) - at(c, 0)), std::fabs(at(d, i) - at(d, 0))));
                change = std::max(change, std::fabs(off[i][a] - off[0][a]));
            }
        const double z = c[0].z, y = d[0].z;
        if (change > 2.0f + 0.3f * size || std::fabs(z - y) > 0.3 * std::max(z, y) + 16) return 1e9f;
    }
    return far;
}

Found compare(Take &now, Take *before) {
    Found f;
    const std::uint64_t began = now_ns();
    now.from.resize(now.corners.size());
    if (before) compare_cameras(now, *before);
    std::int32_t expected = 0;
    for (Strip &s : now.strips) {
        s.moves = 0;
        if (!before) continue;
        const Camera *const cam = s.camera >= 0 ? &now.cameras[static_cast<std::size_t>(s.camera)] : nullptr;
        if (cam && !cam->good) continue;
        const Corner *const c = now.corners.data() + s.first;
        const std::uint32_t probe[3] = {0, s.corners / 2, s.corners - 1};
        const int probes = s.corners > 2 ? 3 : s.corners > 1 ? 2 : 1;
        Four guess[3];
        bool seen = s.depth && cam;
        for (int i = 0; i < probes && seen; ++i) {
            const Four g = go_back(cam->back, c[probe[i]]);
            if (!(c[probe[i]].w > 0) || !(g[3] > 1e-6f)) seen = false;
            else guess[i] = g / g[3];
        }
        const Camera *const by = seen ? cam : nullptr;
        // the scenery stands: what is further away than this is another piece with the same picture on it. People move; and what followed the
        // same part as last time is the same one, however far it went.
        const float near = !cam ? 2.0f : s.zone == 0 ? 0.6f : 3.0f, reach = !cam ? 24.0f : s.zone == 0 ? 3.0f : 40.0f, reach_next = !cam ? 60.0f : s.zone == 0 ? 3.0f : s.tile ? 40.0f : std::clamp(static_cast<float>((c[probe[1 % probes]].z - cam->far_z) * cam->near_z), 30.0f, 640.0f);
        std::int32_t best = -1;
        float far = 1e9f;
        if (expected < static_cast<std::int32_t>(before->strips.size())) {
            far = apart(now, s, *before, before->strips[static_cast<std::size_t>(expected)], by, guess, probe, probes);
            if (far < reach_next) best = expected;
            else far = 1e9f;
        }
        if (far > near) {
            // (one behind the other, the two sides of a spear's shaft look the same: in a fast swing only a much better fit is a better one)
            const float next = best >= 0 && !s.tile ? 0.5f * far : 1e9f;
            int tries = 0;
            for (std::int32_t j = before->head[key_of(s)]; j >= 0 && tries < 300; j = before->strips[static_cast<std::size_t>(j)].next, ++tries) {
                if (j == expected) continue;
                const float d = apart(now, s, *before, before->strips[static_cast<std::size_t>(j)], by, guess, probe, probes);
                if (d < reach && d < next && d + 2.0f < far) far = d, best = j;
            }
        }
        Four *const from = now.from.data() + s.first;
        if (best >= 0) {
            before->strips[static_cast<std::size_t>(best)].taken = true;
            f.in_order += best == expected;
            expected = best + 1;
            const Corner *const d = before->corners.data() + before->strips[static_cast<std::size_t>(best)].first;
            const float *const went = before->strips[static_cast<std::size_t>(best)].went;
            s.went[0] = (static_cast<float>(c[0].x) - static_cast<float>(d[0].x)) * 0.0625f, s.went[1] = (static_cast<float>(c[0].y) - static_cast<float>(d[0].y)) * 0.0625f;
            // flat things (menus, gauges, sparks): one that was already on its way moves on; one that jumps from rest is only shown at its new place
            if (!cam && far > 3.0f && (std::fabs(s.went[0] - went[0]) > 2.0f + 0.6f * std::fabs(s.went[0]) || std::fabs(s.went[1] - went[1]) > 2.0f + 0.6f * std::fabs(s.went[1]))) {
                ++f.lost;
                continue;
            }
            bool same = true, sound = true;
            for (std::uint32_t i = 0; i < s.corners; ++i) {
                same &= c[i].x == d[i].x && c[i].y == d[i].y && c[i].z == d[i].z;
                sound &= c[i].w > 0 && d[i].w > 0;
                from[i] = full(d[i]);
            }
            if (same) { ++f.still; continue; }
            if (sound) { ++f.again, s.moves = 1; continue; }
        }
        if (best < 0 && expected < static_cast<std::int32_t>(before->strips.size()) && alike(s, before->strips[static_cast<std::size_t>(expected)])) ++expected;  // it was this one's turn: the next has its own
        if (!s.depth || !cam) { ++f.lost; continue; }
        bool sound = true;
        for (std::uint32_t i = 0; i < s.corners; ++i) {
            sound &= c[i].w > 0;
            from[i] = go_back(cam->back, c[i]);
        }
        if (sound) ++f.stand, s.moves = 1;
        else ++f.lost;
    }
    f.ms = static_cast<double>(now_ns() - began) / 1e6;
    return f;
}

// ---- putting the corners where they are at part `t` of the way (1: the game's own)
void put_corner(std::uint8_t *p, const Layout &l, const Layout::Place &w, std::uint32_t x, std::uint32_t y, std::uint32_t z) {
    if (l.flg == 0) {
        store(p + w.xyz, x), store(p + w.xyz + 4, y);
        store(p + w.xyz + 8, w.fog ? z << 4 | (load<std::uint32_t>(p + w.xyz + 8) & 0xF000000Fu) : z);
    } else {
        store(p + w.xyz, x | y << 16);
        store(p + w.xyz + 4, w.fog ? z | (load<std::uint32_t>(p + w.xyz + 4) & 0xFF000000u) : z);
    }
}
void own_place(Take &k, const Strip &s) {
    const Layout &l = *s.shape;
    const Corner *c = k.corners.data() + s.first;
    std::uint8_t *p = k.bytes.get() + s.at;
    for (std::uint32_t i = 0; i < s.corners; i += static_cast<std::uint32_t>(l.corners), p += l.bytes)
        for (int j = 0; j < l.corners; ++j, ++c) {
            put_corner(p, l, l.at[j], c->x, c->y, c->z);
            if (s.depth) store(p + l.at[j].st, c->s), store(p + l.at[j].st + 4, c->t), store(p + l.at[j].st + 8, c->q);
        }
}
void place(Take &k, float t, bool last) {
    for (const Take::Begin &b : k.begins) store(k.bytes.get() + b.at, last ? b.number : 0u);  // (which people are hidden is asked only once a frame)
    if (t >= 1.0f && !k.placed) return;
    k.placed = t < 1.0f;
    for (const Strip &s : k.strips) {
        if (!s.moves) continue;
        if (t >= 1.0f) {
            own_place(k, s);
            continue;
        }
        const Layout &l = *s.shape;
        const Corner *c = k.corners.data() + s.first;
        const Four *from = k.from.data() + s.first;
        std::uint8_t *p = k.bytes.get() + s.at;
        bool sound = true;
        for (std::uint32_t i = 0; i < s.corners && sound; i += static_cast<std::uint32_t>(l.corners), p += l.bytes)
            for (int j = 0; j < l.corners; ++j, ++c, ++from) {
                const Four to = full(*c), way = *from + (to - *from) * t;
                const float q = 1.0f / way[3], x = way[0] * q * 16.0f + 0.5f, y = way[1] * q * 16.0f + 0.5f, z = way[2] * q + 0.5f;
                if (!(way[3] > 1e-6f) || !(x >= 0.0f && x < 65536.0f && y >= 0.0f && y < 65536.0f && z >= 0.0f && z < 4294967040.0f)) {
                    sound = false;
                    break;
                }
                put_corner(p, l, l.at[j], static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), static_cast<std::uint32_t>(z));
                if (s.depth) {
                    const float r = c->w * q;
                    store(p + l.at[j].st, c->s * r), store(p + l.at[j].st + 4, c->t * r), store(p + l.at[j].st + 8, q);
                }
            }
        if (!sound) own_place(k, s);  // part of it is behind the camera by then
    }
    for (const Camera &c : k.cameras) {
        if (!c.good) continue;
        const auto mix = [t](float a, float b) { return t >= 1.0f ? b : a + (b - a) * t; };
        for (std::uint32_t j = 0; j < 16; ++j) store(k.bytes.get() + c.at[effects::kMatrix + j], mix(c.m_before[j], c.m[j]));
        for (std::uint32_t j = 0; j < 3; ++j) store(k.bytes.get() + c.at[effects::kTarget + j], mix(c.target_before[j], c.target[j]));
    }
}

// ---- drawing it
struct Registers {
    State state;
    Transfer transfer;
    std::uint8_t carry[4];
    std::size_t carried;
    gif::Readers readers;
};
void keep_registers(Registers &r) {
    r.state = g_state, r.transfer = g_transfer, r.carried = g_carried;
    std::memcpy(r.carry, g_carry, sizeof r.carry);
    gif::readers(r.readers, true);
}
void put_registers(Registers &r) {
    g_state = r.state, g_transfer = r.transfer, g_carried = r.carried;
    std::memcpy(g_carry, r.carry, sizeof r.carry);
    gif::readers(r.readers, false);
    ++g_setup_generation;
}
void work_message(const Take &k, const Message &m) {
    switch (m.type) {
    case queue::kGif: g_source = 0, gif::render(static_cast<int>(m.arg0), k.bytes.get() + m.at, m.arg1); break;
    case queue::kGifReset: gif::render_reset(); break;
    case queue::kVblank:
        trace::frame_start(m.arg0);
#ifdef PS2_GPU
        if (gpu_on()) gpu::flush();
#endif
        break;
    default: break;
    }
}
void work_messages(const Take &k) {
    for (const Message &m : k.messages) work_message(k, m);
}

// `again`: this picture has been drawn before, at another moment. Where it lays the one before over itself, that has to be the game's own last one each
// time, or its trails would fade faster the more pictures there are. So that one is put where the game takes it from, and what the screen
// is to show now is put back afterwards.
void work_off(const Take &k, bool again = false) {
#ifdef PS2_GPU
    if (k.looks_back && gpu_on() && !cpu_raster()) {
        if (!again) {
            gpu::keep_memory(0, kPicture, kPicture);
            return work_messages(k);
        }
        gpu::keep_memory(1, kPicture, kPicture);
        gpu::put_memory(0, kPicture, kPicture);
        work_messages(k);
        gpu::put_memory(1, 0, kPicture);
        return;
    }
#endif
    work_messages(k);
}

// ---- drawn from a tape: worked off once, as the game sent it, with each corner that moves numbered; the graphics card puts them where they are at each
// moment (gpu/tape.inl)
const Take *g_taped = nullptr;
std::size_t g_taped_next = 0;

void from_tape(const Take &k, float t, bool last) {
#ifdef PS2_GPU
    static std::vector<gpu::TapeCamera> cameras;
    cameras.resize(k.cameras.size());
    for (std::size_t i = 0; i < cameras.size(); ++i) {
        const Camera &c = k.cameras[i];
        gpu::TapeCamera &to = cameras[i];
        to.good = c.good;
        for (int j = 0; j < 16; ++j) to.matrix[j] = c.m_before[j] + (c.m[j] - c.m_before[j]) * t;
        for (int j = 0; j < 3; ++j) to.target[j] = c.target_before[j] + (c.target[j] - c.target_before[j]) * t;
    }
    gpu::tape_play(t, last, cameras.data(), cameras.size());
#endif
}

// `compare` runs on a thread of its own, while the drawing thread goes on.
class Beside {
public:
    void start(std::function<void()> work) {
        {
            const std::lock_guard<std::mutex> hold(lock_);
            work_ = std::move(work), done_ = false;
        }
        if (!running_) running_ = true, std::thread([this] { run(); }).detach();
        else come_.notify_one();
    }
    bool done() {
        const std::lock_guard<std::mutex> hold(lock_);
        return done_;
    }
    void wait() {
        std::unique_lock<std::mutex> hold(lock_);
        gone_.wait(hold, [this] { return done_; });
    }

private:
    void run() {
        std::unique_lock<std::mutex> hold(lock_);
        for (;;) {
            come_.wait(hold, [this] { return !done_; });
            hold.unlock();
            work_();
            hold.lock();
            done_ = true;
            gone_.notify_all();
        }
    }
    std::mutex lock_;
    std::condition_variable come_, gone_;
    std::function<void()> work_;
    bool done_ = true, running_ = false;
} &g_beside = *new Beside;  // never torn down: its thread may still wait as the program ends

// ---- the pictures and their moments
// While the pictures of one frame go out, the next frame is made ready in the time between them (`coming`): found again, put on the tape piece by piece. So
// neither has to fit into the gap between two pictures. How many there are goes by what a frame and a picture cost here and by whether they come in time;
// where not even a few more than the game's own can be had, all of this rests, and the game runs as without FPS UNLOCK.
struct Tween {
    std::unique_ptr<Take> filling, coming, playing, before;  // on its way in; being made ready; on the screen; the last one done with
    std::deque<std::unique_ptr<Take>> ready;                 // whole, but not begun
    std::vector<std::unique_ptr<Take>> spare;
    enum Stage { kNew, kWriting, kWritten, kPlain } stage = kNew;  // of `coming`; kPlain: it is not for a tape
    bool asked = false;      // `compare` was started for it, and leaves what it found here
    Found found;
    std::size_t told = 0;    // how many of its messages are on the tape
    Registers registers;
    bool at_start = true;    // the last message worked off was a "present": only there it may begin
    bool old_way = false;    // the rest of this frame goes the old way
    int count = 1, at = 0;   // the pictures of `playing`, the next of them
    float part[8] = {};
    std::uint64_t moment[8] = {};
    bool drawn = false;      // (without a tape) the next one is drawn and waits for its moment
    bool taped = false;      // `playing` is on the tape
    // times, ns
    double now_many = 1;     // pictures a frame, on average
    double lag = 0;          // from the start of a frame to its first picture
    double frame = 0, each = 7e5, pause = 2e5;  // this thread's work for a frame, however many pictures; for each of them; for leaving off
    double needs[120] = {}, costs[32] = {};
    unsigned need_at = 0;
    std::uint64_t spent = 0, spent_playing = 0, next_refresh = 0;  // on `coming` so far, and on what is on the screen now
    // the pace: 0 is as fast as the screen, each step up is slower
    int pace = 0, forced_pace = 0;
    bool changed = false;
    unsigned calm = 0, frames = 0, in_a_row = 0;
    unsigned seen = 0, behind = 0;  // pictures, and those that came late, lately
    std::uint64_t pace_until = 0, pace_hold = 10000000000ull;
    std::uint64_t rest_until = 0, rest_soonest = 0, rest_hold = 5000000000ull, began = 0;
    std::uint32_t rest_frame = 0;
    std::uint64_t rest_look = 0;
    int rest_looks = 0;
    double rest_ms = 0, rest_plain = 0, rest_share = 1;  // this thread's work so far; for a frame without all this, right after it was given up; the share of that at which it is tried again
    // for the log
    Found sums;
    std::uint64_t taking = 0, writing = 0;
    unsigned takes = 0, shown = 0, late = 0, left_out = 0;
    double worst = 0;
    std::uint64_t logged = 0;
} g_tween;

int forced() {  // PS2_BETWEEN=<pictures a frame>: always, and without waiting (runs without a window)
    static const int n = std::clamp(std::atoi(os::env("PS2_BETWEEN").c_str()), 0, 8);
    return n;
}
int slices() {  // PS2_BETWEEN_SLICE=<messages>, with PS2_BETWEEN: before each picture that many of the next frame go on the tape
    static const int n = std::max(0, std::atoi(os::env("PS2_BETWEEN_SLICE").c_str()));
    return n;
}
bool same_place() {  // PS2_BETWEEN_SAME=1: every picture is the game's own, drawn again (does that change anything?)
    static const bool on = os::env("PS2_BETWEEN_SAME") == "1";
    return on;
}
bool log_on() {
    static const bool on = !os::env("PS2_BETWEEN_LOG").empty();
    return on;
}
bool wanted() {
    if (forced()) return true;
#ifdef PS2_GPU
    const GraphicsSettings s = graphics_settings();
    return s.fps_unlock && gpu::has_surface() && !cpu_raster() && ps2::between::most(s.v_sync != 0) > 60;
#else
    return false;
#endif
}

std::unique_ptr<Take> new_take() {
    Tween &g = g_tween;
    if (g.spare.empty()) return std::make_unique<Take>();
    std::unique_ptr<Take> t = std::move(g.spare.back());
    g.spare.pop_back();
    t->clear();
    return t;
}
void done_with(std::unique_ptr<Take> &t) {
    if (t && g_tween.spare.size() < 5) g_tween.spare.push_back(std::move(t));
    t.reset();
}

// False: the message at hand cannot be kept.
bool take_in() {
    Tween &g = g_tween;
    queue::Header h;
    const std::uint8_t *payload = nullptr;
    if (!queue::render().peek(h, payload)) return true;
    const std::uint64_t from = now_ns();
    bool all = true;
    while (all && queue::render().peek(h, payload)) {
        trip::serve_all();
        if (!g.filling) g.filling = new_take();
        Take &k = *g.filling;
        switch (h.type) {
        case queue::kGif: {
            const std::size_t at = k.keep(payload, h.bytes);
            k.messages.push_back({h.type, h.bytes, h.arg0, h.arg1, at});
            read_along(k, h.arg0, at, h.arg1);
            break;
        }
        case queue::kGifReset:
            for (Reader &r : g_readers) r = {};
            [[fallthrough]];
        case queue::kVblank: k.messages.push_back({h.type, h.bytes, h.arg0, h.arg1, 0}); break;
        case queue::kPresent:
            std::memcpy(&k.regs, payload, sizeof k.regs);
            std::memcpy(&k.started, payload + sizeof k.regs, sizeof k.started);
            k.number = h.arg0, k.arrived = now_ns();
            whole(k);
            g.ready.push_back(std::move(g.filling));
            break;
        default: all = false; continue;
        }
        queue::render().pop(h);
    }
    const std::uint64_t took = now_ns() - from;
    g.spent += took, g.taking += took;
    return all;
}

// ---- making the next frame ready
bool begin_tape(Take &k) {
#ifdef PS2_GPU
    if (!gpu_on() || cpu_raster() || k.once || trace::any()) return false;
    k.from.resize(k.corners.size());
    if (!gpu::tape_begin(k.looks_back, k.corners.data(), reinterpret_cast<const float *>(k.from.data()), static_cast<std::uint32_t>(k.corners.size()))) return false;
    g_taped = &k, g_taped_next = 0;
    return true;
#else
    return false;
#endif
}
// Its messages from the one numbered `next` on, until that time or `most` of them. True: all of them are on the tape.
bool write_tape(Take &k, std::size_t &next, std::uint64_t until, std::size_t most) {
#ifdef PS2_GPU
    const auto no_numbers = [] { for (Vertex &v : g_state.queue) v.last(v.f, 0); };
    if (!next) no_numbers();
    gpu::tape_resume();
    g_sources = true;
    for (std::size_t n = 0; next < k.messages.size() && n < most; ++n) {
        work_message(k, k.messages[next++]);
        if ((n & 3u) == 3 && now_ns() >= until) break;
    }
    g_sources = false, g_source = 0;
    if (next < k.messages.size()) {
        gpu::tape_pause();
        return false;
    }
    no_numbers();
    g_taped = nullptr;
    gpu::tape_end();
#endif
    return true;
}

void prepare(std::uint64_t until, std::size_t most = ~std::size_t{0}) {
    Tween &g = g_tween;
    Take &k = *g.coming;
    const std::uint64_t from = now_ns();
    if (g.stage == Tween::kNew) {
        g.told = 0;
        g.stage = Tween::kPlain;
        if (!k.once) {
            if (g.asked) g_beside.wait();
            const Found f = g.asked ? g.found : Found{};
            g.asked = false;
            g.sums.again += f.again, g.sums.in_order += f.in_order, g.sums.stand += f.stand, g.sums.lost += f.lost, g.sums.still += f.still, g.sums.ms += f.ms;
            if (forced() != 1 && begin_tape(k)) g.stage = Tween::kWriting;
        }
    }
    const std::uint64_t begun = now_ns();
    if (g.stage == Tween::kWriting && write_tape(k, g.told, until, most)) g.stage = Tween::kWritten;
    g.writing += now_ns() - begun;
    g.spent += now_ns() - from;
}

template <class Show> void show(Take &k, bool last, const Show &on_present) {
    Tween &g = g_tween;
    g_present_frame = k.number;
    ps2::between::g_part = last ? 0 : g.at + 1;
    on_present(k.regs);
    ps2::between::g_part = 0;
    if (!last) return;
    g_presented.fetch_add(1);
    queue::notify(g_presented);
}

// Everything kept is worked off as the game sent it; from here on this frame goes the old way.
template <class Show> void settle(const Show &on_present) {
    Tween &g = g_tween;
    if (g.asked) g_beside.wait(), g.asked = false;
    ps2::between::g_behind = 0;
    const auto plain = [&](std::unique_ptr<Take> &k, bool again) {
        if (again) put_registers(g.registers);
        place(*k, 1.0f, true);
        work_off(*k, again);
        show(*k, true, on_present);
        done_with(k);
    };
    const auto played = [&](std::unique_ptr<Take> &k) {
        from_tape(*k, 1.0f, true);
        show(*k, true, on_present);
        done_with(k);
    };
    if (g.playing) {
        if (g.taped) played(g.playing);
        else if (g.drawn && g.at + 1 == g.count) show(*g.playing, true, on_present), done_with(g.playing);
        else plain(g.playing, g.at > 0 || g.drawn);
    }
    if (g.coming) {
        if (g.stage == Tween::kWriting) prepare(~0ull);  // (what is begun has to be done: the drawing goes by it already)
        if (g.stage == Tween::kWritten) {
#ifdef PS2_GPU
            gpu::tape_turn();
#endif
            played(g.coming);
        } else plain(g.coming, false);
    }
    for (auto &k : g.ready) plain(k, false);
    g.ready.clear();
    g.at_start = !g.filling;
    if (g.filling) work_off(*g.filling), done_with(g.filling);
#ifdef PS2_GPU
    if (gpu_on()) gpu::tape_rest();
#endif
    done_with(g.before);
    g.taped = g.drawn = false, g.stage = Tween::kNew;
    g.spent = 0, g.frames = 0;
    for (Reader &r : g_readers) r = {};
    ps2::between::g_rate.store(0, std::memory_order_relaxed), ps2::between::g_pictures.store(1.0f, std::memory_order_relaxed), ps2::between::g_extra.store(0.0f, std::memory_order_relaxed);
}

// ---- how many pictures, and when
struct Beat {
    double between = 0;       // two pictures, ns; 0: at this pace there is nothing to gain
    int n = 0;                // so many a frame, all alike; 0: as the refreshes fall
};
struct Clock {
    bool known = false, follows = false;
    std::uint64_t vblank = 0, refresh = 0;
    double step = 0, hz = 0;
    bool waits = false;
};
Beat beat(const Clock &c, int pace) {
    if (c.known && !c.follows) {  // the screen's own beat, 144 or 75 a second: every refresh, every second one, ...
        const double r = static_cast<double>(c.refresh) * (pace + 1);
        return c.step / r > 1.15 ? Beat{r, 0} : Beat{};
    }
    const int asked = graphics_settings().fps_unlock, limit = asked > 60 ? asked / 60 : 8;
    const int fastest = std::min(limit, c.waits ? (c.hz > 0 ? std::clamp(static_cast<int>(std::lround(c.hz * c.step / 1e9)), 1, 8) : 1) : 4);
    int n = fastest;
    for (int left = pace; left > 0 && n > 1; --left)
        do --n;
        while (n > 1 && c.waits && fastest % n);  // (on a screen that is waited for, a picture stands for whole refreshes)
    return n > 1 ? Beat{c.step / n, n} : Beat{};
}

void rest(std::uint64_t now, const char *why) {
    Tween &g = g_tween;
    if (now - g.began > 60000000000ull) g.rest_hold = 5000000000ull;  // (it went well for long: something else has come up)
    g.rest_until = now + g.rest_hold, g.rest_soonest = now + 5000000000ull;
    g.rest_hold = std::min<std::uint64_t>(g.rest_hold * 2, 80000000000ull);
    g.rest_looks = 0, g.rest_plain = 0;
    g.rest_share = g.pace || !(g.frame > 0) ? 0.85 : std::clamp((0.9 * ps2::between::kStep - 1.2 * g.each) / g.frame, 0.4, 0.9);
    if (log_on())
        std::fprintf(stderr, "[between] %.1f: rests for %.0f s, %s: a frame %.2f ms, a picture %.2f ms, the card %.2f ms, %u of %u late, pace %d\n", static_cast<double>(now % 100000000000ull) / 1e6, static_cast<double>(g.rest_until - now) / 1e9, why, g.frame / 1e6, g.each / 1e6,
#ifdef PS2_GPU
                     gpu::picture_ms(),
#else
                     0.0,
#endif
                     g.behind, g.seen, g.pace);
}

// After it was given up: tried again after 5, 10, 20 ... 80 seconds, or as soon as a frame costs this thread clearly less than it did then.
bool resting() {
    Tween &g = g_tween;
    if (!g.rest_until) return false;
    const std::uint32_t n = g_presented.load(std::memory_order_relaxed);
    if (g.rest_looks && n - g.rest_frame < 60) return true;
    const double ms = ps2::pace_log::drawing_ms(), each = g.rest_looks ? (ms - g.rest_ms) / (n - g.rest_frame) : 0;
    const std::uint64_t now = now_ns();
    const double took = g.rest_looks ? static_cast<double>(now - g.rest_look) / (n - g.rest_frame) : 0;
    g.rest_ms = ms, g.rest_frame = n, g.rest_look = now;
    if (++g.rest_looks == 3) g.rest_plain = each;  // (the first second still holds the change)
    if (took > 1.03 * ps2::between::kStep) return true;  // the game's own pictures are already too much here: more would only slow it down
#ifdef PS2_GPU
    if (gpu::picture_ms() * 1e6 > 0.85 * ps2::between::kStep) return true;
#endif
    if (now < g.rest_until && (g.rest_looks < 4 || now < g.rest_soonest || !(g.rest_plain > 0) || each > g.rest_plain * g.rest_share)) return true;
    if (log_on()) std::fprintf(stderr, "[between] %.1f: tries again: a frame took %.2f ms without, now %.2f\n", static_cast<double>(now % 100000000000ull) / 1e6, g.rest_plain, each);
    g.rest_until = 0;
    return false;
}

// How many pictures this one gets, where each stands and when it is shown.
void plan(Take &k) {
    Tween &g = g_tween;
    const std::uint64_t now = now_ns();
    g.at = 0, g.count = 1, g.drawn = false, g.part[0] = 1.0f, g.moment[0] = 0;
    if (!g.frames++) {  // it begins (again)
        g.began = now, g.lag = 0, g.pace = g.forced_pace = 0, g.in_a_row = 0, g.changed = false, g.calm = g.seen = g.behind = 0, g.need_at = 0, g.next_refresh = 0, g.pace_until = 0, g.pace_hold = 10000000000ull;
        std::fill(std::begin(g.needs), std::end(g.needs), 0.0);
    } else {  // what two thirds of the last 32 stayed below (the first few make buffers and programs, and say nothing)
        const unsigned n = std::clamp(g.frames, 4u, 35u) - 3;
        g.costs[(g.frames < 4 ? 0 : g.frames - 4) % 32] = static_cast<double>(std::min<std::uint64_t>(g.spent, 50000000));
        double sorted[32];
        std::copy_n(g.costs, n, sorted);
        std::nth_element(sorted, sorted + n * 2 / 3, sorted + n);
        g.frame = sorted[n * 2 / 3];
    }
    g.spent = 0;
    const bool settled = g.frames > 60;
    // Not for this PC, or not here: that shows within a few frames, and must not hold the game up for longer.
    // (Another one waiting is no sign of it by itself: with a long lag the next frame is there before this one's first picture is due.)
    const bool waiting = !g.ready.empty() && (!k.started || static_cast<double>(now) - static_cast<double>(k.started) > g.lag + ps2::between::kStep);
    g.in_a_row = waiting ? g.in_a_row + 1 : 0;
    if (!forced() && ((g.frames > 6 && g.frame + g.each > 0.97 * ps2::between::kStep) || g.in_a_row > 6)) {
        rest(now, g.in_a_row > 6 ? "frames are waiting" : "a frame takes too long");
        return;
    }
    if (forced()) {
        static const bool taping = os::env("PS2_TAPE") != "0";
        g.count = k.once || (taping && !g.taped) ? 1 : forced();
        for (int i = 0; i < g.count; ++i) g.part[i] = static_cast<float>(i + 1) / static_cast<float>(g.count), g.moment[i] = 0;
        return;
    }
    if (waiting) {  // only catch up
        if (settled) g.seen += 2, g.behind += 2;
        return;
    }
    ps2::between::Screen screen;
    {
        const std::lock_guard<std::mutex> hold(ps2::between::g_screen_mutex);
        screen = ps2::between::g_screen;
    }
    Clock c;
    c.waits = graphics_settings().v_sync != 0 || screen.pretended, c.hz = screen.hz;
    c.known = c.waits && screen.timing && screen.timing(c.vblank, c.refresh) && c.refresh > 1000000;
    c.follows = c.known && screen.follows;
    const double step = c.step = screen.follows ? static_cast<double>(screen.follows) : ps2::between::kStep;
    const double need = static_cast<double>(now) - static_cast<double>(k.started) + g.each + 3e5;
    if (!k.started || need < 0 || need > 4 * step) return;  // nobody keeps time (no speed limit), or a long stop

    // The lag: what all but the slowest two of the last 120 frames needed. More than the game waits for would hold it up.
    g.needs[g.need_at++ % 120] = need;
    double sorted[120];
    std::copy(std::begin(g.needs), std::end(g.needs), sorted);
    std::nth_element(sorted, sorted + 117, sorted + 120);
    const double aim = std::min(sorted[117], 1.6 * step);
    if (aim > g.lag) g.lag = aim;
    else g.lag = std::max(aim, g.lag - 20e3);

    // The pace: late pictures slow it down for a while; what cannot be done at all is not tried.
    if (g.seen >= 60) {
        if (g.changed) g.changed = false;  // (the graphics card still had the pictures of the old pace to do)
        else if (g.behind * 5 > g.seen && settled) ++g.pace, g.changed = true, g.pace_until = now + g.pace_hold, g.pace_hold = std::min<std::uint64_t>(g.pace_hold * 2, 160000000000ull);
        else if (g.pace && now > g.pace_until) --g.pace;
        else if (!g.pace && now > g.pace_until + 60000000000ull) g.pace_hold = 10000000000ull;
        g.seen = g.behind = 0;
    }
    const auto fits = [&](const Beat &b, double share) { return g.frame + step / b.between * g.each < share * step; };
    int pace = g.pace;
    Beat b = beat(c, pace);
    while (b.between > 0 && !fits(b, 0.92)) b = beat(c, ++pace);
    if (pace > g.forced_pace) g.forced_pace = pace, g.calm = 0;  // slower at once, faster only after two calm seconds
    else if (pace < g.forced_pace && (++g.calm > 120 || !settled)) g.forced_pace = pace, g.calm = 0;
    else if (pace == g.forced_pace) g.calm = 0;
    b = beat(c, g.forced_pace);
    if (!(b.between > 0)) {
        if (settled) rest(now, g.pace ? "they came late" : "a frame leaves no room for more pictures");
        return;
    }
    const double from = static_cast<double>(k.started) + g.lag, to = from + step;
    if (!g.taped) {  // cannot be drawn more than once: where its last one would be
        g.moment[0] = static_cast<std::uint64_t>(to - b.between);
        return;
    }
    if (!b.n) {
        double next = static_cast<double>(g.next_refresh);
        const double base = static_cast<double>(c.vblank) + static_cast<double>(c.refresh) * 0.5;
        if (next <= from || next > from + b.between * 1.5) {  // begins, or lost its place: the first refresh after, half of one early
            next = base + std::ceil((from - base) / static_cast<double>(c.refresh) + 1e-6) * static_cast<double>(c.refresh);
        } else {  // drift between the two clocks
            const double off = (next - base) / static_cast<double>(c.refresh);
            next -= (off - std::round(off)) * static_cast<double>(c.refresh) * 0.1;
        }
        int n = 0;
        for (; next <= to && n < 8; next += b.between, ++n) g.part[n] = static_cast<float>((next - from) / step), g.moment[n] = static_cast<std::uint64_t>(next);
        g.next_refresh = static_cast<std::uint64_t>(next);
        if (n) g.count = n;
        else g.moment[0] = static_cast<std::uint64_t>(to);
        return;
    }
    double lag = g.lag;
    if (c.follows) {  // the frames begin a sixteenth of a refresh after one: pictures go out in the middle
        static int steps = 0;  // whole refreshes in `lag`
        const double r = static_cast<double>(c.refresh), first = r * 7 / 16;
        const int least = std::max(0, static_cast<int>(std::ceil((g.lag - first) / r)));
        if (least > steps || g.lag < first + (steps - 1) * r - 3e5) steps = least;
        lag = first + steps * r;
    }
    g.count = b.n;
    for (int i = 0; i < b.n; ++i) g.part[i] = static_cast<float>(i + 1) / static_cast<float>(b.n), g.moment[i] = k.started + static_cast<std::uint64_t>(lag + step * i / b.n);
}

void report() {
    Tween &g = g_tween;
    const std::uint64_t now = now_ns();
    if (!g.logged) g.logged = now;
    const double seconds = static_cast<double>(now - g.logged) / 1e9;
    if (seconds < 1.0) return;
    ps2::between::g_rate.store(static_cast<int>(g.shown / seconds + 0.5), std::memory_order_relaxed);
    if (log_on() && g.takes)
        std::fprintf(stderr, "[between] %.0f pictures a second of %.0f; a frame: %u parts found again (%u in order), %u taken as standing, %u left, %u unmoved, %.2f ms to find them, %.2f to take them in, %.2f to write them down; a frame %.2f ms, a picture %.2f ms, the card %.2f ms, lag %.1f ms, late %u, left out %u, worst %.2f ms, pace %d%s\n",
                     g.shown / seconds, g.takes / seconds, g.sums.again / g.takes, g.sums.in_order / g.takes, g.sums.stand / g.takes, g.sums.lost / g.takes, g.sums.still / g.takes, g.sums.ms / g.takes, static_cast<double>(g.taking) / 1e6 / g.takes, static_cast<double>(g.writing) / 1e6 / g.takes, g.frame / 1e6, g.each / 1e6,
#ifdef PS2_GPU
                     gpu::picture_ms(),
#else
                     0.0,
#endif
                     g.lag / 1e6, g.late, g.left_out, g.worst / 1e6, g.forced_pace, g.taped ? "" : ", no tape");
    g.taking = g.writing = 0, g.sums = {}, g.takes = g.shown = g.late = g.left_out = 0, g.worst = 0, g.logged = now;
}

// The next thing to do. Rendered::idle with `mine` false: render_pending goes on the old way.
template <class Show> Rendered step(const Show &on_present, double budget_ms, bool &mine) {
    Tween &g = g_tween;
    mine = false;
    if (g.old_way) return Rendered::idle;
    const bool busy = g.playing || g.coming || g.filling || !g.ready.empty();
    bool on = wanted() && (forced() || !resting());
#ifdef PS2_GPU
    if (on && busy && gpu_on() && gpu::scale_waits()) on = false;  // (the resolution changes at the next picture)
#endif
    if (!on) {
        if (busy) settle(on_present), g.old_way = !g.at_start;
        return Rendered::idle;
    }
    if (!busy && !g.at_start) return Rendered::idle;
    mine = true;
    const std::uint64_t until = now_ns() + static_cast<std::uint64_t>(budget_ms * 1e6);
    for (;;) {
        if (!take_in()) {
            settle(on_present);
            g.old_way = true, mine = false;
            return Rendered::idle;
        }
        if (!g.coming && !g.ready.empty()) {
            g.coming = std::move(g.ready.front());
            g.ready.pop_front();
            g.stage = Tween::kNew;
            g.asked = !g.coming->once && !same_place();
            if (g.asked) g_beside.start([&g, now = g.coming.get(), before = g.playing ? g.playing.get() : g.before.get()] { g.found = compare(*now, before); });
        }
        if (!g.playing) {
            if (!g.coming) return Rendered::idle;
            if (g.stage < Tween::kWritten) {
                prepare(until);
                if (g.stage < Tween::kWritten) return Rendered::busy;
            }
            g.taped = g.stage == Tween::kWritten;
#ifdef PS2_GPU
            if (gpu_on()) gpu::tape_turn();
#endif
            g.playing = std::move(g.coming);
            g.playing->planned = now_ns();
            plan(*g.playing);
            ++g.takes;
            g.now_many += (g.count - g.now_many) * 0.05;
            ps2::between::g_pictures.store(static_cast<float>(g.now_many), std::memory_order_relaxed);
            ps2::between::g_extra.store(static_cast<float>((g.now_many - 1) * g.each / 1e6), std::memory_order_relaxed);
            continue;
        }
        Take &k = *g.playing;
        if (forced() && slices() && g.taped) {  // (a test: the next frame in small pieces between these pictures)
            for (int i = 0; i < 40 && !g.coming && g.ready.empty() && take_in(); ++i) queue::render().wait_for_work(1);
            if (!g.coming && !g.ready.empty()) continue;
            if (g.coming && g.stage < Tween::kWritten) prepare(~0ull, static_cast<std::size_t>(slices()));
        }
        if (!g.taped && !g.drawn) {  // the old way: worked off again for each picture
            const std::uint64_t began = now_ns();
            const bool last = g.at + 1 == g.count;
            const float part = same_place() ? 1.0f : g.part[g.at];
            ps2::between::g_behind = 1.0f - part;
            if (g.at) put_registers(g.registers);
            else if (g.count > 1) keep_registers(g.registers);
            place(k, part, last);
            work_off(k, g.at > 0);
            g.drawn = true;
            g.spent_playing += now_ns() - began;
            continue;
        }
        const std::uint64_t due = g.moment[g.at], now = now_ns();
        if (due > now + 30000) {
            if (now > until) return Rendered::busy;
            const std::uint64_t left = due - now, leave = static_cast<std::uint64_t>(g.pause) + 150000;
            if (g.coming && (g.stage == Tween::kWriting || (g.stage == Tween::kNew && (!g.asked || g_beside.done()))) && left > leave + 400000) {
                const std::uint64_t stop = std::min(due - leave, until);
                prepare(stop);
                if (const std::uint64_t end = now_ns(); g.stage == Tween::kWriting && end > stop) g.pause += (static_cast<double>(std::min<std::uint64_t>(end - stop, 1500000)) - g.pause) * 0.1;
                continue;
            }
            if (left > 3000000) queue::render().wait_for_work(1);
            else if (left > 700000) queue::nap(left - 500000);
            continue;
        }
        if (due) {
            if (g.taped)  // those whose time has passed already are left out
                while (g.at + 1 < g.count && g.moment[g.at + 1] <= now) ++g.at, ++g.behind, ++g.seen, ++g.left_out;
            const double off = static_cast<double>(now - std::min(now, g.moment[g.at]));
            ++g.seen, g.behind += off > 3e6;
            g.worst = std::max(g.worst, off), g.late += off > 1e6;
        }
        const bool last = g.at + 1 == g.count;
        if (g.taped) {
            const float part = same_place() ? 1.0f : g.part[g.at];
            ps2::between::g_behind = 1.0f - part;
            from_tape(k, part, last);
        }
        show(k, last, on_present);
        ps2::between::g_behind = 0;
        g.spent_playing += std::min<std::uint64_t>(now_ns() - now, 1500000);  // (more is waiting for the screen)
        g.each += (static_cast<double>(std::min<std::uint64_t>(g.spent_playing, 50000000)) - g.each) * 0.05;
        g.spent_playing = 0, ++g.shown;
        g.drawn = false;
        if (last) {
            done_with(g.before);
            g.before = std::move(g.playing);
        } else ++g.at;
        report();
        return Rendered::presented;
    }
}

}  // namespace tween

void find_source(const std::uint8_t *data) {
    using namespace tween;
    g_source = 0;
    const Take &k = *g_taped;
    const auto at = static_cast<std::uint32_t>(data - k.bytes.get());
    while (g_taped_next < k.strips.size() && k.strips[g_taped_next].at < at) ++g_taped_next;
    if (g_taped_next == k.strips.size() || k.strips[g_taped_next].at != at) return;
    if (const Strip &s = k.strips[g_taped_next]; s.moves) g_source = (s.first + 1) | (s.depth ? 1u << 23 : 0u);
}
