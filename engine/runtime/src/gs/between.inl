// Part of gs.cpp, before render_pending: FPS UNLOCK (ps2/between.hpp).
//
// The drawing thread gets the game's work as messages, "present" after each picture. With FPS UNLOCK they are not worked off as they come but kept
// (Take). When a picture is whole, each strip of it is looked for in the picture before: same texture, same number of corners, same places on the
// texture, nearest to where the camera's own movement would have put it. The camera of both pictures comes with the drawing (effects.cpp, mark), so
// what is not found again is taken to stand still in the world. Then the picture is drawn once for each moment the screen wants, the corners put
// between the two on the way (as x w, y w, z w, w, so it is a straight way through the world, not over the screen).
//
// All that comes after (batches, effects, upscalers, the game's own copies of the picture) sees ordinary pictures. What has to be done at once (the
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
float pictures() { return g_pictures.load(std::memory_order_relaxed); }
int rate() { return g_rate.load(std::memory_order_relaxed); }
bool marks() {
    static const bool always = !os::env("PS2_BETWEEN").empty();
    return always || graphics_settings().fps_unlock;
}
int most(bool waits) {
    const std::lock_guard<std::mutex> hold(g_screen_mutex);
    if (!waits && !g_screen.pretended) return 240;
    return g_screen.hz > 66.0 ? std::min(360, static_cast<int>(g_screen.hz + 0.5)) : 60;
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
struct Corner {  // as the game sent it; w is 1 / q (1 where there is none)
    std::uint32_t x, y, z;
    float s, t, w, q;
};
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
    std::uint64_t started = 0, arrived = 0;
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
void work_messages(const Take &k) {
    for (const Message &m : k.messages) switch (m.type) {
        case queue::kGif: gif::render(static_cast<int>(m.arg0), k.bytes.get() + m.at, m.arg1); break;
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

// ---- the pictures and their moments
struct Tween {
    std::unique_ptr<Take> filling, playing, before;
    std::deque<std::unique_ptr<Take>> ready;
    std::vector<std::unique_ptr<Take>> spare;
    Registers registers;
    bool at_start = true;    // the last message worked off was a "present": only there it may begin
    bool old_way = false;    // the rest of this frame goes the old way
    int count = 1, at = 0;   // the pictures of `playing`, the next of them
    float part[8] = {};
    std::uint64_t moment[8] = {};
    bool drawn = false;      // the next one is drawn and waits for its moment
    // times, ns
    double now_many = 1;         // pictures a frame, on average
    double lag = 0, each = 2e6;  // from the start of a frame to its first picture; the work for one picture
    double needs[120] = {};
    unsigned need_at = 0;
    std::uint64_t spent = 0, next_refresh = 0;
    bool follows = false;
    int steps = 0;           // whole refreshes in `lag`
    int pictures = 2;        // a frame, now
    unsigned calm = 0;
    // pictures that keep coming late (a weak card): fewer of them for a while
    int most = 8;
    unsigned seen = 0, behind = 0;
    std::uint64_t most_until = 0, hold = 10000000000ull;
    // for the log
    Found sums;
    unsigned takes = 0, shown = 0, late = 0;
    double worst = 0;
    std::uint64_t logged = 0;
} g_tween;

int forced() {  // PS2_BETWEEN=<pictures a frame>: always, and without waiting (runs without a window)
    static const int n = std::clamp(std::atoi(os::env("PS2_BETWEEN").c_str()), 0, 8);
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
    if (t && g_tween.spare.size() < 4) g_tween.spare.push_back(std::move(t));
    t.reset();
}

// False: the message at hand cannot be kept.
bool take_in() {
    Tween &g = g_tween;
    queue::Header h;
    const std::uint8_t *payload = nullptr;
    while (queue::render().peek(h, payload)) {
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
        default: return false;
        }
        queue::render().pop(h);
    }
    return true;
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
    const auto plain = [&](std::unique_ptr<Take> &k, bool again) {
        if (again) put_registers(g.registers);
        place(*k, 1.0f, true);
        work_off(*k, again);
        show(*k, true, on_present);
        done_with(k);
    };
    if (g.playing) {
        if (g.drawn && g.at + 1 == g.count) show(*g.playing, true, on_present), done_with(g.playing);
        else plain(g.playing, g.at > 0 || g.drawn);
    }
    for (auto &k : g.ready) plain(k, false);
    g.ready.clear();
    g.at_start = !g.filling;
    if (g.filling) work_off(*g.filling), done_with(g.filling);
    done_with(g.before);
    g.drawn = false, ps2::between::g_behind = 0;
    for (Reader &r : g_readers) r = {};
    ps2::between::g_rate.store(0, std::memory_order_relaxed), ps2::between::g_pictures.store(1.0f, std::memory_order_relaxed);
}

// How many pictures this one gets, where each stands and when it is shown.
void plan(Take &k) {
    Tween &g = g_tween;
    g.at = 0, g.count = 1, g.drawn = false, g.part[0] = 1.0f, g.moment[0] = 0;
    if (forced()) {
        g.count = k.once ? 1 : forced();
        for (int i = 0; i < g.count; ++i) g.part[i] = static_cast<float>(i + 1) / static_cast<float>(g.count), g.moment[i] = 0;
        return;
    }
    if (!g.ready.empty() || k.once) return;  // another one is waiting already: only catch up
    ps2::between::Screen screen;
    {
        const std::lock_guard<std::mutex> hold(ps2::between::g_screen_mutex);
        screen = ps2::between::g_screen;
    }
    const bool waits = graphics_settings().v_sync != 0 || screen.pretended;
    std::uint64_t vblank = 0, refresh = 0;
    const bool known = waits && screen.timing && screen.timing(vblank, refresh) && refresh > 1000000;
    const double step = screen.follows ? static_cast<double>(screen.follows) : ps2::between::kStep;
    const double need = static_cast<double>(k.arrived) - static_cast<double>(k.started) + g.each * 1.2 + 4e5;
    if (!k.started || need < 0 || need > 4 * step) return;  // nobody keeps time (no speed limit), or a long stop
    // The lag: what all but the slowest two of the last 120 frames needed.
    g.needs[g.need_at++ % 120] = need;
    double sorted[120];
    std::copy(std::begin(g.needs), std::end(g.needs), sorted);
    std::nth_element(sorted, sorted + 117, sorted + 120);
    const double aim = std::min(sorted[117], 2.5 * step);
    if (aim > g.lag) g.lag = aim;
    else g.lag = std::max(aim, g.lag - 20e3);

    double can = std::max(1.0, 0.85 * step / g.each);
    if (++g.seen >= 90) {
        const std::uint64_t now = now_ns();
        if (g.behind * 4 > g.seen && g.now_many > 1) g.most = std::max(1, static_cast<int>(g.now_many + 0.5) - 1), g.most_until = now + g.hold, g.hold = std::min<std::uint64_t>(g.hold * 2, 160000000000ull);
        else if (g.most < 8 && now > g.most_until) g.most = 8;
        else if (g.most == 8 && now > g.most_until + 60000000000ull) g.hold = 10000000000ull;
        g.seen = g.behind = 0;
    }
    can = std::min(can, static_cast<double>(g.most));
    if (known && !screen.follows) {
        // The screen's own beat, 144 or 75 a second: a picture for each refresh, wherever that falls between two steps of the game.
        const double r = static_cast<double>(refresh) * std::max(1.0, std::ceil(step / (static_cast<double>(refresh) * can) - 0.02));
        const double from = static_cast<double>(k.started) + g.lag, to = from + step;
        double next = static_cast<double>(g.next_refresh);
        if (next <= from || next > from + r * 1.5) {  // begins, or lost its place: the first refresh after, half of one early
            const double base = static_cast<double>(vblank) + static_cast<double>(refresh) * 0.5;
            next = base + std::ceil((from - base) / static_cast<double>(refresh) + 1e-6) * static_cast<double>(refresh);
        } else {  // drift between the two clocks
            const double base = static_cast<double>(vblank) + static_cast<double>(refresh) * 0.5, off = (next - base) / static_cast<double>(refresh);
            next -= (off - std::round(off)) * static_cast<double>(refresh) * 0.1;
        }
        int n = 0;
        for (; next <= to && n < 8; next += r, ++n) g.part[n] = static_cast<float>((next - from) / step), g.moment[n] = static_cast<std::uint64_t>(next);
        g.next_refresh = static_cast<std::uint64_t>(next);
        if (n) g.count = n;
        else g.moment[0] = static_cast<std::uint64_t>(to);
        return;
    }
    int n = waits ? (screen.hz > 0 ? std::clamp(static_cast<int>(std::lround(screen.hz * step / 1e9)), 1, 6) : 1) : 4;
    int most = std::max(1, static_cast<int>(can));
    while (most > 1 && n % most) --most;  // evenly: 4 or 2 of 4
    if (n < most) most = n;
    // down at once, up only after two calm seconds
    if (most < g.pictures) g.pictures = most, g.calm = 0;
    else if (most > g.pictures && ++g.calm > 120) g.pictures = most, g.calm = 0;
    else if (most == g.pictures) g.calm = 0;
    n = std::min(g.pictures, n);
    double lag = g.lag;
    g.follows = screen.follows && known;
    if (screen.follows && known) {  // the frames begin a sixteenth of a refresh after one: pictures go out in the middle
        const double r = static_cast<double>(refresh), first = r * 7 / 16;
        const int steps = std::max(0, static_cast<int>(std::ceil((g.lag - first) / r)));
        if (steps > g.steps || g.lag < first + (g.steps - 1) * r - 3e5) g.steps = steps;
        lag = first + g.steps * r;
    }
    g.count = n;
    for (int i = 0; i < n; ++i) g.part[i] = static_cast<float>(i + 1) / static_cast<float>(n), g.moment[i] = k.started + static_cast<std::uint64_t>(lag + step * i / n);
}

void report() {
    Tween &g = g_tween;
    const std::uint64_t now = now_ns();
    if (!g.logged) g.logged = now;
    const double seconds = static_cast<double>(now - g.logged) / 1e9;
    if (seconds < 1.0) return;
    ps2::between::g_rate.store(static_cast<int>(g.shown / seconds + 0.5), std::memory_order_relaxed);
    if (log_on() && g.takes)
        std::fprintf(stderr, "[between] %.0f pictures a second of %.0f; a frame: %u parts found again (%u in order), %u taken as standing, %u left, %u unmoved, %.2f ms to find them; a picture %.2f ms, lag %.1f ms, late %u, worst %.2f ms, at most %d%s\n",
                     g.shown / seconds, g.takes / seconds, g.sums.again / g.takes, g.sums.in_order / g.takes, g.sums.stand / g.takes, g.sums.lost / g.takes, g.sums.still / g.takes, g.sums.ms / g.takes, g.each / 1e6, g.lag / 1e6, g.late, g.worst / 1e6, g.most, g.follows ? ", with the screen" : "");
    g.sums = {}, g.takes = g.shown = g.late = 0, g.worst = 0, g.logged = now;
}

// The next thing to do. Rendered::idle with `mine` false: render_pending goes on the old way.
template <class Show> Rendered step(const Show &on_present, double budget_ms, bool &mine) {
    Tween &g = g_tween;
    mine = false;
    if (g.old_way) return Rendered::idle;
    const bool busy = g.playing || g.filling || !g.ready.empty();
    if (!wanted()) {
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
        if (!g.playing) {
            if (g.ready.empty()) return Rendered::idle;
            g.playing = std::move(g.ready.front());
            g.ready.pop_front();
            const std::uint64_t began = now_ns();
            const Found f = same_place() ? Found{} : compare(*g.playing, g.before.get());
            plan(*g.playing);
            g.now_many += (g.count - g.now_many) * 0.05;
            ps2::between::g_pictures.store(static_cast<float>(g.now_many), std::memory_order_relaxed);
            g.spent = now_ns() - began;
            g.sums.again += f.again, g.sums.in_order += f.in_order, g.sums.stand += f.stand, g.sums.lost += f.lost, g.sums.still += f.still, g.sums.ms += f.ms, ++g.takes;
        }
        Take &k = *g.playing;
        const bool last = g.at + 1 == g.count;
        if (!g.drawn) {
            const std::uint64_t began = now_ns();
            if (g.at) put_registers(g.registers);
            else keep_registers(g.registers);
            place(k, same_place() ? 1.0f : g.part[g.at], last);
            ps2::between::g_behind = same_place() ? 0.0f : 1.0f - g.part[g.at];
            work_off(k, g.at > 0);
            g.drawn = true;
            g.spent += now_ns() - began;
            continue;
        }
        const std::uint64_t due = g.moment[g.at], now = now_ns();
        if (due > now + 30000) {
            if (now > until) return Rendered::busy;
            const std::uint64_t left = due - now;
            if (left > 3000000) queue::render().wait_for_work(1);
            else if (left > 700000) queue::nap(left - 500000);
            continue;
        }
        if (due) {
            g.behind += last && now > due + 3500000;
            const double off = static_cast<double>(now - std::min(now, due));
            g.worst = std::max(g.worst, off), g.late += off > 1e6;
        }
        show(k, last, on_present);
        ps2::between::g_behind = 0;
        g.spent += std::min<std::uint64_t>(now_ns() - now, 1500000);  // (more is waiting for the screen)
        g.each += (static_cast<double>(std::min<std::uint64_t>(g.spent, 50000000)) - g.each) * 0.05;
        g.spent = 0, ++g.shown;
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
