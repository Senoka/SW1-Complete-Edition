// Part of gpu.cpp, before fx.inl: the people's triangles, for the shadow maps (fx.inl) and for TAA (taa.inl). The drawing thread only
// notes them down, one line of the cache each; what they are wanted for is worked out by a few helper threads while it goes on.

// Calls work(0) to work(n - 1), several at once, and waits for all of them: for making shaders.
template <class Work>
void at_once(int n, Work &&work) {
#ifndef __EMSCRIPTEN__
    std::atomic<int> next{0};
    const auto run = [&] {
        for (int i; (i = next.fetch_add(1)) < n;) work(i);
    };
    std::vector<std::thread> more;
    const int threads = std::min(n, std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 1, 1, 12));
    for (int i = 1; i < threads; ++i) more.emplace_back(run);
    run();
    for (std::thread &t : more) t.join();
#else
    for (int i = 0; i < n; ++i) work(i);
#endif
}

// ---- the helpers
class Crew {
public:
    static Crew &get() {
        static Crew *const crew = new Crew;  // never torn down: the threads may still wait as the program ends
        return *crew;
    }
    int hands() const { return hands_; }
    // Waking a thread costs the one that wakes it 5 to 10 microseconds, a hundred times a picture. So another helper is only called when there are
    // more pieces than helpers up: one that is up takes the next piece by itself, and looks out for more for a moment before it lies down.
    void add(std::function<void()> work) {
        bool call;
        {
            const std::lock_guard<std::mutex> hold(lock_);
            work_.push_back(std::move(work));
            pieces_.store(static_cast<int>(work_.size()), std::memory_order_release);
            call = asleep_ > called_ && static_cast<int>(work_.size()) > hands_ - asleep_ + called_;
            if (call) ++called_;
        }
        if (call) wake_.notify_one();
    }
    bool help() {  // does one piece itself, if there is one
        std::function<void()> work;
        {
            const std::lock_guard<std::mutex> hold(lock_);
            if (work_.empty()) return false;
            work = std::move(work_.front());
            work_.pop_front();
            pieces_.store(static_cast<int>(work_.size()), std::memory_order_release);
        }
        work();
        return true;
    }

private:
    Crew() {
        const unsigned cores = std::thread::hardware_concurrency();
        hands_ = cores >= 12 ? 4 : cores >= 8 ? 3 : cores >= 6 ? 2 : 1;
        for (int i = 0; i < hands_; ++i)
            std::thread([this] {
                for (;;) {
                    for (int i = 0; i < 600 && !pieces_.load(std::memory_order_acquire); ++i) pause();
                    std::function<void()> work;
                    {
                        std::unique_lock<std::mutex> hold(lock_);
                        while (work_.empty()) {
                            ++asleep_;
                            wake_.wait(hold);
                            --asleep_;
                            if (called_) --called_;
                        }
                        work = std::move(work_.front());
                        work_.pop_front();
                        pieces_.store(static_cast<int>(work_.size()), std::memory_order_release);
                    }
                    work();
                }
            }).detach();
    }
    static void pause() {
#if defined(__x86_64__) || defined(__i386__)
        __builtin_ia32_pause();
#endif
    }
    int hands_ = 1, asleep_ = 0, called_ = 0;  // helpers lying down, and how many of them have been called
    std::atomic<int> pieces_{0};
    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> work_;
};

// Pieces of work that are waited for together.
class Pieces {
public:
    void add(std::function<void()> work) {
        left_.fetch_add(1, std::memory_order_relaxed);
        Crew::get().add([this, work = std::move(work)] {
            work();
            if (left_.fetch_sub(1, std::memory_order_acq_rel) == 1) left_.notify_all();
        });
    }
    void wait() {
        while (left_.load(std::memory_order_acquire)) {
            if (Crew::get().help()) continue;
            if (const int now = left_.load(std::memory_order_acquire)) left_.wait(now, std::memory_order_acquire);
        }
    }

private:
    std::atomic<int> left_{0};
};

// ---- the list
struct alignas(64) PersonTri {  // as the game sent it: a corner's place (sixteenths of a dot), z, and its place on the picture sheet (s / q, t / q)
    std::uint16_t x[3], y[3];
    std::uint32_t z[3];
    float s[3], t[3];
    std::uint32_t tex;
    std::uint32_t from[3];  // the corners' numbers (tape.inl), 0: they stand still
};
static_assert(sizeof(PersonTri) == 64);

struct People {
    std::vector<PersonTri> list;
    std::size_t count = 0;
    std::vector<std::int32_t> head, next;  // by what a triangle shows: for the picture after (find)
    Pieces sorted;
    bool asked = false;  // to be sorted

    static std::uint32_t shows(const PersonTri &t) {
        std::uint32_t h = t.tex * 0x9E3779B1u;
        for (int i = 0; i < 3; ++i) {
            h = (h ^ static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(t.s[i] * 128.0f + 0.37f)))) * 0x85EBCA77u;
            h = (h ^ static_cast<std::uint32_t>(static_cast<std::int32_t>(std::floor(t.t[i] * 128.0f + 0.37f)))) * 0xC2B2AE3Du;
        }
        return (h ^ h >> 15) & 0x7FFFu;
    }
    void sort() {
        head.assign(0x8000, -1);
        next.resize(count);
        for (std::size_t j = count; j-- > 0;) {
            const std::uint32_t h = shows(list[j]);
            next[j] = head[h], head[h] = static_cast<std::int32_t>(j);
        }
    }
};
std::shared_ptr<People> g_people_now = std::make_shared<People>(), g_people_before;
std::vector<std::shared_ptr<People>> g_people_spare;
std::uint32_t g_people_caster_z = ~0u;  // PeopleWork::caster_z of the people being drawn

bool person_of(PersonTri &t, const Vertex *v, std::uint64_t tex0) {
    if (!v[0].z || !v[1].z || !v[2].z) return false;
    for (int i = 0; i < 3; ++i) {
        const float q = v[i].q != 0 ? 1.0f / v[i].q : 1.0f;
        t.x[i] = static_cast<std::uint16_t>(v[i].x), t.y[i] = static_cast<std::uint16_t>(v[i].y), t.z[i] = v[i].z;
        t.s[i] = v[i].s * q, t.t[i] = v[i].t * q;
        t.from[i] = v[i].source();
    }
    t.tex = static_cast<std::uint32_t>(tex0 & 0x3FFFu);
    return true;
}
void person(const Vertex *v, std::uint64_t tex0) {
    crowd_settle();
    People &p = *g_people_now;
    if (p.count >= p.list.size()) {
        if (p.count > 400000) return;
        p.list.resize(std::max<std::size_t>(p.list.size() * 2, 32768));
    }
    if (person_of(p.list[p.count], v, tex0)) ++p.count;
}

// Where the people are at part `t` of the way from the picture before, and where they were in the last one shown (tape.inl)
struct PeopleWay {
    const TapeCorner *corners = nullptr;
    const float *from = nullptr;
    float t = 1, before = 1;
};

// What the helpers make of a picture's people.
struct PeopleWork {
    std::shared_ptr<People> now, before;
    PeopleWay way;
    float to_world[4][4] = {}, was[4][4] = {}, eye[3] = {}, A = 0, B = 0;  // the camera, as fx.wgsl has it (0-3, 4-7, 11, 10)
    std::uint32_t caster_z = ~0u;  // farther than this nobody casts a shadow; ~0: no shadows wanted
    bool moves_wanted = false;
    struct Part {
        std::vector<std::uint32_t> casters, moves;  // x | y << 16 and z a corner; the same and x | y << 16 before
    };
    std::vector<Part> parts;
    Pieces pieces;

    PeopleWork() = default;
    PeopleWork(const PeopleWork &) = delete;
    ~PeopleWork() { pieces.wait(); }  // the helpers write into it

    // A triangle's corners at part `t` of the way. False: one of them is behind the camera there.
    bool put(const PersonTri &p, float t, std::uint32_t *xy, std::uint32_t *z) const {
        typedef float F4 __attribute__((vector_size(16)));
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t n = p.from[k] & 0x7FFFFFu;
            if (!n || t >= 1.0f) {
                xy[k] = p.x[k] | static_cast<std::uint32_t>(p.y[k]) << 16, z[k] = p.z[k];
                continue;
            }
            const float w = way.corners[n - 1].w;
            F4 was_there;
            std::memcpy(&was_there, way.from + static_cast<std::size_t>(n - 1) * 4, 16);
            const F4 there = F4{static_cast<float>(p.x[k]) * 0.0625f * w, static_cast<float>(p.y[k]) * 0.0625f * w, static_cast<float>(p.z[k]) * w, w};
            const F4 here = was_there + (there - was_there) * F4{t, t, t, t};
            const float q = 1.0f / here[3], x = here[0] * q * 16.0f + 0.5f, y = here[1] * q * 16.0f + 0.5f, deep = here[2] * q + 0.5f;
            if (!(here[3] > 1e-6f) || !(x >= 0.0f && x < 65536.0f && y >= 0.0f && y < 65536.0f && deep >= 0.0f && deep < 4294967040.0f)) return false;
            xy[k] = static_cast<std::uint32_t>(x) | static_cast<std::uint32_t>(y) << 16, z[k] = static_cast<std::uint32_t>(deep);
        }
        return true;
    }

    void cast(std::size_t from, std::size_t to, Part &out) const {
        out.casters.resize((to - from) * 6);
        std::uint32_t *w = out.casters.data();
        for (std::size_t i = from; i < to; ++i) {
            const PersonTri &t = now->list[i];
            if (std::max({t.z[0], t.z[1], t.z[2]}) < caster_z) continue;  // too far off
            std::uint32_t xy[3], z[3];
            if (!put(t, way.t, xy, z)) continue;
            for (int k = 0; k < 3; ++k) *w++ = xy[k], *w++ = z[k];
        }
        out.casters.resize(static_cast<std::size_t>(w - out.casters.data()));
    }

    // The same as find(), for a picture of a tape: there everybody's way is known.
    void follow(std::size_t from, std::size_t to, Part &out) const {
        out.moves.resize((to - from) * 9);
        std::uint32_t *w = out.moves.data();
        for (std::size_t i = from; i < to; ++i) {
            const PersonTri &t = now->list[i];
            std::uint32_t xy[3], z[3], old_xy[3], old_z[3];
            if (!put(t, way.t, xy, z) || !put(t, way.before, old_xy, old_z)) continue;
            for (int k = 0; k < 3; ++k) *w++ = xy[k], *w++ = z[k], *w++ = old_xy[k];
        }
        out.moves.resize(static_cast<std::size_t>(w - out.moves.data()));
    }

    // For each triangle the same one of the picture before. They come in the same order, person by person, so mostly the place in the list tells;
    // where people have come or gone, the nearest one that shows the same piece of the same sheet is taken.
    void find(std::size_t from, std::size_t to, Part &out) const {
        const std::vector<PersonTri> &old = before->list;
        const std::ptrdiff_t many = static_cast<std::ptrdiff_t>(before->count);
        const auto same = [](const PersonTri &a, const PersonTri &b) {
            if (a.tex != b.tex) return false;
            bool ok = true;
            for (int i = 0; i < 3; ++i) ok &= (std::fabs(a.s[i] - b.s[i]) < 0.0025f) & (std::fabs(a.t[i] - b.t[i]) < 0.0025f);
            return ok;
        };
        out.moves.resize((to - from) * 9);
        std::uint32_t *w = out.moves.data();
        std::ptrdiff_t shift = 0;
        bool have = false;
        float allowed = 3.0f;
        for (std::size_t i = from; i < to; ++i) {
            const PersonTri &t = now->list[i];
            // where the first corner would have been if only the camera had moved
            const float x = t.x[0] / 16.0f, y = t.y[0] / 16.0f, far = B / (static_cast<float>(t.z[0]) + 0.5f - A);
            float at[3], here[4];
            for (int k = 0; k < 3; ++k) at[k] = eye[k] + far * (x * to_world[0][k] + y * to_world[1][k] + A * to_world[2][k] + to_world[3][k]);
            for (int k = 0; k < 4; ++k) here[k] = at[0] * was[0][k] + at[1] * was[1][k] + at[2] * was[2][k] + was[3][k];
            if (!(here[3] > 1e-3f)) continue;
            const float cx = here[0] / here[3], cy = here[1] / here[3];
            const auto off = [&](const PersonTri &b) { return std::max(std::fabs(b.x[0] / 16.0f - cx), std::fabs(b.y[0] / 16.0f - cy) * 2.0f); };
            std::ptrdiff_t j = static_cast<std::ptrdiff_t>(i) + shift;
            bool found = have && (i & 63u) && j >= 0 && j < many && off(old[static_cast<std::size_t>(j)]) <= allowed && same(t, old[static_cast<std::size_t>(j)]);
            if (!found) {
                float least = 40.0f;
                for (std::int32_t k = before->head[People::shows(t)]; k >= 0; k = before->next[static_cast<std::size_t>(k)]) {
                    const PersonTri &b = old[static_cast<std::size_t>(k)];
                    const float d = off(b);
                    if (d < least && same(t, b)) least = d, j = k, found = true;
                }
                if (!found) continue;
                shift = j - static_cast<std::ptrdiff_t>(i), have = true, allowed = std::max(3.0f, least * 1.5f + 1.0f);
            }
            const PersonTri &b = old[static_cast<std::size_t>(j)];
            for (int k = 0; k < 3; ++k) *w++ = t.x[k] | static_cast<std::uint32_t>(t.y[k]) << 16, *w++ = t.z[k], *w++ = b.x[k] | static_cast<std::uint32_t>(b.y[k]) << 16;
        }
        out.moves.resize(static_cast<std::size_t>(w - out.moves.data()));
    }

    void start() {
        const std::size_t n = now->count, hands = static_cast<std::size_t>(Crew::get().hands()), step = std::max<std::size_t>((n / (hands + 1) + 64) & ~std::size_t{63}, 4096);
        const bool follow_them = moves_wanted && way.corners, find_them = !follow_them && moves_wanted && before && before->count, cast_them = caster_z != ~0u;
        if (find_them && !before->asked) {
            before->asked = true;
            before->sorted.add([p = before] { p->sort(); });
        }
        parts.resize(n ? (n + step - 1) / step : 0);
        if (!find_them && !follow_them && !cast_them) return;
        for (std::size_t i = 0; i < parts.size(); ++i)
            pieces.add([this, i, step, n, find_them, follow_them, cast_them] {
                const std::size_t from = i * step, to = std::min(n, from + step);
                if (cast_them) cast(from, to, parts[i]);
                if (follow_them) follow(from, to, parts[i]);
                if (find_them) {
                    before->sorted.wait();
                    find(from, to, parts[i]);
                }
            });
    }
    std::size_t casters() const {
        std::size_t n = 0;
        for (const Part &p : parts) n += p.casters.size();
        return n;
    }
    std::size_t moves() const {
        std::size_t n = 0;
        for (const Part &p : parts) n += p.moves.size();
        return n;
    }
};

// A picture's people are complete: gives them to `w`, and makes room for the next. `follow`: the next picture will ask for these.
void people_done(PeopleWork &w, bool follow) {
    w.now = g_people_now;
    w.before = follow ? g_people_before : nullptr;
    if (follow && !g_writing) {
        const std::shared_ptr<People> p = g_people_now;
        p->asked = true;
        p->sorted.add([p] { p->sort(); });
    }
    if (g_people_before) g_people_spare.push_back(std::move(g_people_before));
    g_people_before = follow ? g_people_now : nullptr;
    if (!follow) g_people_spare.push_back(g_people_now);
    g_people_now = nullptr;
    for (std::size_t i = 0; i < g_people_spare.size() && !g_people_now; ++i)
        if (g_people_spare[i].use_count() == 1) {
            g_people_now = std::move(g_people_spare[i]);
            g_people_spare.erase(g_people_spare.begin() + static_cast<std::ptrdiff_t>(i));
        }
    if (!g_people_now) g_people_now = std::make_shared<People>();
    g_people_now->count = 0, g_people_now->asked = false;
}

// The parts one after the other into a buffer of the graphics card, from `at` on.
void people_upload(WGPUBuffer buffer, std::uint64_t at, const PeopleWork &w, std::vector<std::uint32_t> PeopleWork::Part::*which) {
    for (const PeopleWork::Part &p : w.parts) {
        const std::vector<std::uint32_t> &words = p.*which;
        if (words.empty()) continue;
        wgpuQueueWriteBuffer(g_queue, buffer, at, words.data(), words.size() * 4);
        at += words.size() * 4;
    }
}
