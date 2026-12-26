// TROOP DETAIL: people far off are drawn with fewer triangles.
// (Poses are left alone: the game takes hits from them, so fewer of them for people far off changes the fights, and saves next to nothing.)
//
// The game has one model for each kind of soldier, of some 1500 triangles (an officer has 4000), and draws a man of a few dots with all of them.
// Here three lighter ones are made of each, with about a half, a quarter and an eighth of the triangles, by a thread of their own as soon as the
// kind is first seen (simplify). They are made of the model's own corners only, so its texture, light and bones fit as they are. Before the
// people of a picture are drawn (effects.cpp, mark) everybody's drawing slot gets the model for the size they have on the screen, and after
// it the game's own again: nothing but the drawing sees it.
//
// A model (0x80 bytes): +0C its list of parts (count, quadwords, address, ?), +78 how many. A part is a row of batches for the vector unit:
// UNPACK V4-32 of the strip's four lines of head (the last is the GIF tag, NLOOP corners) and its corners, then MSCAL 2. A corner is a line
// (s, t, 8000 = ends no triangle, bones) and for each bone two lines (normal, the bone's place) (position, weight), both times the weight.
#include "ps2/lighter.hpp"
#include "ps2/memory.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace ps2::lighter {
namespace {

using u32 = std::uint32_t;

constexpr u32 kGp = 0x00364AF0u, kSlotSize = 0x3A0u, kPersonSize = 0x2E0u, kPeople = 244, kMen = 224, kBones = 0x06104830u, kBonesSize = 0x50u;
// (the slots from kMen on are for horses and the like: always in full)
constexpr u32 kRoom = 0x09000000u, kRoomEnd = 0x0A000000u;  // the lighter models: used round and round
constexpr u32 kModel = 0x80u, kMark = 0x5357434Cu;          // behind each of ours: kMark, this run's number, the game's own
constexpr int kLevels = 3;
constexpr float kShare[kLevels] = {0.5f, 0.25f, 0.125f};
constexpr u32 kMostLines = 139, kMostCorners = 27;          // of a batch, as the game's own

std::atomic<int> g_detail{0};
int g_ease = 0;       // load()
bool g_warm = false;  // it may soon be more: the lighter models are made
int g_crowd = 0;      // people listed for the last picture
// A man's height on the screen, in dots of the console's 640 across, below which he gets the first, second and third lighter model.
constexpr float kHeight[4][kLevels] = {{0, 0, 0}, {40, 21, 11}, {62, 33, 17}, {110, 55, 28}};

// ---- making them

struct Vec {
    double x = 0, y = 0, z = 0;
    Vec operator-(const Vec &o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator+(const Vec &o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator*(double k) const { return {x * k, y * k, z * k}; }
};
double dot(const Vec &a, const Vec &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec cross(const Vec &a, const Vec &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Quadric {  // the squared distances from planes, summed up
    double a[10] = {};
    void add(const Vec &n, double d, double weight) {
        const double v[4] = {n.x, n.y, n.z, d};
        for (int i = 0, k = 0; i < 4; ++i)
            for (int j = i; j < 4; ++j) a[k++] += v[i] * v[j] * weight;
    }
    void add(const Quadric &o) {
        for (int i = 0; i < 10; ++i) a[i] += o.a[i];
    }
    double at(const Vec &p) const {
        return a[0] * p.x * p.x + 2 * a[1] * p.x * p.y + 2 * a[2] * p.x * p.z + 2 * a[3] * p.x + a[4] * p.y * p.y + 2 * a[5] * p.y * p.z + 2 * a[6] * p.y + a[7] * p.z * p.z + 2 * a[8] * p.z + a[9];
    }
};

struct Corner {
    std::vector<u32> words;  // as in the batch, the 8000 taken out
    int place = 0, head = 0;
    u32 bone = 0;  // the one that moves it most
};
struct Triangle {
    int c[3];
    bool gone = false;
};
using Head = std::array<u32, 16>;

struct Mesh {
    std::vector<Head> heads;
    std::vector<Corner> corners;
    std::vector<Vec> places;
    std::vector<Triangle> triangles;
};

float as_float(u32 v) {
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

// Reads a part. False: it is not made as described above.
bool read(const std::vector<u32> &d, const std::vector<float> &bones, Mesh &m) {
    std::map<Head, int> heads;
    std::map<std::vector<u32>, int> corners;
    std::map<std::array<int, 3>, int> places;
    std::size_t i = 0;
    while (i < d.size()) {
        const u32 code = d[i++];
        if (!code || code == 0x14000002u) continue;
        const std::size_t lines = code >> 16 & 0xFFu, end = i + lines * 4;
        if ((code & 0xFF00FFFFu) != 0x6C008000u || lines < 4 || end > d.size()) return false;
        Head head;
        std::copy_n(d.begin() + static_cast<std::ptrdiff_t>(i), 16, head.begin());
        const u32 many = head[12] & 0x7FFFu;
        head[12] &= ~0x7FFFu;
        const int h = heads.emplace(head, static_cast<int>(heads.size())).first->second;
        if (h == static_cast<int>(m.heads.size())) m.heads.push_back(head);
        i += 16;
        int strip[3] = {-1, -1, -1};
        for (u32 k = 0; k < many; ++k) {
            if (i + 4 > end) return false;
            const u32 n = d[i + 3];
            if (n < 1 || n > 4 || i + 4 + 8 * n > end || (d[i + 2] & ~0x8000u)) return false;
            Corner c;
            c.words.assign(d.begin() + static_cast<std::ptrdiff_t>(i), d.begin() + static_cast<std::ptrdiff_t>(i + 4 + 8 * n));
            c.words[2] = 0;
            c.head = h;
            Vec at;
            float most = -1;
            for (u32 b = 0; b < n; ++b) {
                const u32 *w = &d[i + 4 + 8 * b];
                const std::size_t row = w[3];
                if ((row & 3u) || (row + 4) * 4 > bones.size()) return false;
                const float *mat = &bones[row * 4], p[4] = {as_float(w[4]), as_float(w[5]), as_float(w[6]), as_float(w[7])};
                double v[3];
                for (int a = 0; a < 3; ++a) v[a] = double(p[0]) * mat[a] + double(p[1]) * mat[4 + a] + double(p[2]) * mat[8 + a] + double(p[3]) * mat[12 + a];
                at = at + Vec{v[0], v[1], v[2]};
                if (p[3] > most) most = p[3], c.bone = w[3];
            }
            if (!(std::fabs(at.x) < 1e5 && std::fabs(at.y) < 1e5 && std::fabs(at.z) < 1e5)) return false;
            const bool ends = !(d[i + 2] & 0x8000u);
            i += 4 + 8 * n;
            std::vector<u32> key = c.words;
            key.push_back(static_cast<u32>(h));
            const auto found = corners.emplace(std::move(key), static_cast<int>(m.corners.size()));
            if (found.second) {
                const std::array<int, 3> cell = {static_cast<int>(std::lround(at.x * 20)), static_cast<int>(std::lround(at.y * 20)), static_cast<int>(std::lround(at.z * 20))};
                const auto place = places.emplace(cell, static_cast<int>(m.places.size()));
                if (place.second) m.places.push_back(at);
                c.place = place.first->second;
                m.corners.push_back(std::move(c));
            }
            strip[0] = strip[1], strip[1] = strip[2], strip[2] = found.first->second;
            if (!ends) continue;
            if (strip[0] < 0) {
                if (k >= 2) return false;
                continue;
            }
            const int a = m.corners[static_cast<std::size_t>(strip[0])].place, b = m.corners[static_cast<std::size_t>(strip[1])].place, e = m.corners[static_cast<std::size_t>(strip[2])].place;
            if (a != b && b != e && a != e) m.triangles.push_back({{strip[0], strip[1], strip[2]}});
        }
        if (i != end) return false;
    }
    return !m.triangles.empty();
}

// Takes triangles out, the least missed first: one corner at a time moves onto a neighbour.
class Simplifier {
public:
    explicit Simplifier(Mesh &mesh) : m(mesh), q_(mesh.places.size()), round_(mesh.places.size()), age_(mesh.places.size()) {
        std::map<std::pair<int, int>, std::vector<int>> edges;
        for (std::size_t t = 0; t < m.triangles.size(); ++t) {
            int p[3];
            for (int i = 0; i < 3; ++i) p[i] = place(static_cast<int>(t), i), round_[at(p[i])].push_back(static_cast<int>(t));
            const Vec n = cross(m.places[at(p[1])] - m.places[at(p[0])], m.places[at(p[2])] - m.places[at(p[0])]);
            const double size = std::sqrt(dot(n, n));
            if (size > 1e-9) {
                const Vec u = n * (1 / size);
                for (int i = 0; i < 3; ++i) q_[at(p[i])].add(u, -dot(u, m.places[at(p[0])]), size / 2);
            }
            for (int i = 0; i < 3; ++i) edges[std::minmax(p[i], p[(i + 1) % 3])].push_back(static_cast<int>(t));
            ++left_;
        }
        for (const auto &[e, ts] : edges) {  // where the cloth ends, its edge has to stay where it is
            if (ts.size() == 2) continue;
            const Vec a = m.places[at(e.first)], along = m.places[at(e.second)] - a;
            for (const int t : ts) {
                const Vec n = normal(t, -1, -1), side = cross(along, n);
                const double size = std::sqrt(dot(side, side));
                if (size < 1e-9) continue;
                const Vec u = side * (1 / size);
                for (const int p : {e.first, e.second}) q_[at(p)].add(u, -dot(u, a), dot(along, along) * 3);
            }
        }
        for (std::size_t p = 0; p < m.places.size(); ++p) offer(static_cast<int>(p));
    }

    // What the next one costs, or -1: there is none.
    double next() {
        while (!heap_.empty()) {
            const Step &s = heap_.top();
            if (s.age_from == age_[at(s.from)] && s.age_to == age_[at(s.to)] && !round_[at(s.from)].empty()) return s.cost;
            heap_.pop();
        }
        return -1;
    }
    void step() {
        const Step s = heap_.top();
        heap_.pop();
        take(s.from, s.to);
    }
    // From here on seams may shift and small pieces may go: for men of a few dots.
    void loosen() {
        if (loose_) return;
        loose_ = true;
        for (std::size_t p = 0; p < m.places.size(); ++p) offer(static_cast<int>(p));
    }
    int left() const { return left_; }

private:
    struct Step {
        double cost;
        int from, to, age_from, age_to;
        bool operator<(const Step &o) const { return cost > o.cost; }
    };
    static std::size_t at(int i) { return static_cast<std::size_t>(i); }
    int place(int t, int i) const { return m.corners[at(m.triangles[at(t)].c[i])].place; }
    int corner(int t, int p) const {  // the triangle's corner at a place
        for (int i = 0; i < 3; ++i)
            if (place(t, i) == p) return i;
        return -1;
    }
    Vec normal(int t, int from, int to) const {  // with `from` moved onto `to`
        Vec p[3];
        for (int i = 0; i < 3; ++i) {
            const int k = place(t, i);
            p[i] = m.places[at(k == from ? to : k)];
        }
        return cross(p[1] - p[0], p[2] - p[0]);
    }
    std::set<int> next_to(int p) const {
        std::set<int> out;
        for (const int t : round_[at(p)])
            for (int i = 0; i < 3; ++i)
                if (place(t, i) != p) out.insert(place(t, i));
        return out;
    }
    bool same_sheet(int a, int b) const {
        const Corner &x = m.corners[at(a)], &y = m.corners[at(b)];
        return x.head == y.head && x.words[0] == y.words[0] && x.words[1] == y.words[1];
    }
    // The corner at `to` that each corner at `from` becomes: the one across the edge they share. Empty: a seam of the picture sheet would tear.
    std::vector<std::pair<int, int>> becomes(int from, int to) const {
        std::vector<std::pair<int, int>> map;
        for (const int t : round_[at(from)]) {
            const int i = corner(t, from), j = corner(t, to);
            if (j >= 0) map.emplace_back(m.triangles[at(t)].c[i], m.triangles[at(t)].c[j]);
        }
        const std::size_t known = map.size();
        for (const int t : round_[at(from)]) {
            if (corner(t, to) >= 0) continue;
            const int c = m.triangles[at(t)].c[corner(t, from)];
            if (std::any_of(map.begin(), map.end(), [&](const auto &e) { return e.first == c; })) continue;
            std::size_t k = 0;
            while (k < known && !same_sheet(map[k].first, c)) ++k;
            if (k == known) {
                if (!loose_) return {};
                float least = 1e9f;  // the nearest on the picture sheet
                for (std::size_t i = 0; i < known; ++i) {
                    const Corner &x = m.corners[at(map[i].second)], &y = m.corners[at(c)];
                    const float d = x.head == y.head ? std::fabs(as_float(x.words[0]) - as_float(y.words[0])) + std::fabs(as_float(x.words[1]) - as_float(y.words[1])) : 1e9f;
                    if (d < least) least = d, k = i;
                }
                if (!(least < 0.15f)) return {};
            }
            map.emplace_back(c, map[k].second);
        }
        return map;
    }
    double cost(int from, int to) const {
        constexpr double kNo = -1;
        int shared = 0;
        double area = 0, lost = 0;  // of the cloth round `from`; what of it nothing covers any more
        for (const int t : round_[at(from)]) shared += corner(t, to) >= 0;
        if (!shared) return kNo;
        const std::set<int> a = next_to(from), b = next_to(to);
        int common = 0;
        for (const int p : a) common += b.count(p) != 0;
        if (common != shared && !loose_) return kNo;
        bool edge = false;  // `from` lies on the edge of the cloth: it may move along it only
        for (const int p : a) {
            int n = 0;
            for (const int t : round_[at(from)]) n += corner(t, p) >= 0;
            edge |= n != 2;
        }
        if (edge && shared == 2 && !loose_) return kNo;
        for (const int t : round_[at(from)]) {
            const Vec n = normal(t, -1, -1);
            const double size = std::sqrt(dot(n, n)) / 2;
            area += size, lost += size;
            if (corner(t, to) >= 0) continue;
            const Vec after = normal(t, from, to);
            if (dot(n, after) < (loose_ ? -0.2 : 0.25) * std::sqrt(dot(n, n) * dot(after, after)) || dot(after, after) < 1e-6) return kNo;
            lost -= std::sqrt(dot(after, after)) / 2;
        }
        if (becomes(from, to).empty()) return kNo;
        const Vec way = m.places[at(to)] - m.places[at(from)];
        Quadric q = q_[at(from)];
        q.add(q_[at(to)]);
        double c = std::max(q.at(m.places[at(to)]), 0.0) + 1e-3 * dot(way, way) * area;
        u32 x = 0, y = 0;  // from one bone's skin onto another's: flat now, but not when it bends
        for (const int t : round_[at(from)]) x = m.corners[at(m.triangles[at(t)].c[corner(t, from)])].bone;
        for (const int t : round_[at(to)]) y = m.corners[at(m.triangles[at(t)].c[corner(t, to)])].bone;
        if (lost > 0) c += 4 * lost * lost;
        if (x != y) c += 0.03 * dot(way, way) * area;
        return c;
    }
    void offer(int p) {
        for (const int o : next_to(p)) {
            const double c = cost(p, o);
            if (c >= 0) heap_.push({c, p, o, age_[at(p)], age_[at(o)]});
        }
    }
    void take(int from, int to) {
        const auto map = becomes(from, to);
        const std::set<int> about = next_to(from);
        for (const int t : round_[at(from)]) {
            if (corner(t, to) >= 0) {
                m.triangles[at(t)].gone = true;
                --left_;
                for (int i = 0; i < 3; ++i) {
                    const int p = place(t, i);
                    if (p != from) std::erase(round_[at(p)], t);
                }
                continue;
            }
            int &c = m.triangles[at(t)].c[corner(t, from)];
            c = std::find_if(map.begin(), map.end(), [&](const auto &e) { return e.first == c; })->second;
            round_[at(to)].push_back(t);
        }
        round_[at(from)].clear();
        q_[at(to)].add(q_[at(from)]);
        std::set<int> changed = about;
        changed.erase(from);
        changed.insert(to);
        for (const int p : changed) ++age_[at(p)];
        std::set<int> again = changed;
        for (const int p : changed)
            for (const int o : next_to(p)) again.insert(o);
        for (const int p : again) {
            if (changed.count(p)) offer(p);
            else
                for (const int o : next_to(p))
                    if (changed.count(o)) {
                        const double c = cost(p, o);
                        if (c >= 0) heap_.push({c, p, o, age_[at(p)], age_[at(o)]});
                    }
        }
    }

    Mesh &m;
    std::vector<Quadric> q_;
    std::vector<std::vector<int>> round_;  // a place's triangles
    std::vector<int> age_;
    std::priority_queue<Step> heap_;
    int left_ = 0;
    bool loose_ = false;
};

// The triangles that are left, as strips in batches.
std::vector<u32> write(const Mesh &m) {
    std::vector<int> open;
    std::map<std::pair<int, int>, std::vector<int>> by_edge;  // of corners
    for (std::size_t t = 0; t < m.triangles.size(); ++t) {
        if (m.triangles[t].gone) continue;
        open.push_back(static_cast<int>(t));
        for (int i = 0; i < 3; ++i) by_edge[std::minmax(m.triangles[t].c[i], m.triangles[t].c[(i + 1) % 3])].push_back(static_cast<int>(t));
    }
    std::vector<char> used(m.triangles.size());
    const auto follow = [&](std::vector<int> &strip, std::vector<int> &took) {  // goes on from the strip's last two corners
        for (;;) {
            const auto e = by_edge.find(std::minmax(strip[strip.size() - 2], strip.back()));
            if (e == by_edge.end()) return;
            int next = -1;
            for (const int t : e->second)
                if (!used[static_cast<std::size_t>(t)]) next = t;
            if (next < 0) return;
            used[static_cast<std::size_t>(next)] = 1;
            took.push_back(next);
            for (const int c : m.triangles[static_cast<std::size_t>(next)].c)
                if (c != strip[strip.size() - 2] && c != strip.back()) {
                    strip.push_back(c);
                    break;
                }
        }
    };
    std::vector<std::vector<std::vector<int>>> strips(m.heads.size());
    for (const int t : open) {
        if (used[static_cast<std::size_t>(t)]) continue;
        const int *c = m.triangles[static_cast<std::size_t>(t)].c;
        std::vector<int> best;
        int turn = 0;
        for (int pass = 0; pass < 4; ++pass) {  // three ways to begin; the longest is taken
            const int r = pass < 3 ? pass : turn;
            std::vector<int> strip = {c[r], c[(r + 1) % 3], c[(r + 2) % 3]}, took = {t};
            used[static_cast<std::size_t>(t)] = 1;
            follow(strip, took);
            if (pass == 3) {
                std::reverse(strip.begin(), strip.end());
                follow(strip, took);
                best = std::move(strip);
                break;
            }
            for (const int k : took) used[static_cast<std::size_t>(k)] = 0;
            if (strip.size() > best.size()) best = std::move(strip), turn = r;
        }
        strips[static_cast<std::size_t>(m.corners[static_cast<std::size_t>(c[0])].head)].push_back(std::move(best));
    }
    std::vector<u32> out;
    for (std::size_t h = 0; h < strips.size(); ++h) {
        std::vector<u32> body;
        u32 corners = 0;
        const auto close = [&] {
            if (!corners) return;
            Head head = m.heads[h];
            head[12] |= corners;
            out.push_back(0x6C008000u | static_cast<u32>(4 + body.size() / 4) << 16);
            out.insert(out.end(), head.begin(), head.end());
            out.insert(out.end(), body.begin(), body.end());
            out.push_back(0x14000002u);
            body.clear();
            corners = 0;
        };
        const auto put = [&](int c, bool ends) {
            const std::vector<u32> &w = m.corners[static_cast<std::size_t>(c)].words;
            body.insert(body.end(), w.begin(), w.end());
            if (!ends) body[body.size() - w.size() + 2] = 0x8000u;
            ++corners;
        };
        const auto fits = [&](const std::vector<int> &s, std::size_t from, std::size_t n) {
            std::size_t lines = 4 + body.size() / 4;
            for (std::size_t i = from; i < from + n; ++i) lines += m.corners[static_cast<std::size_t>(s[i])].words.size() / 4;
            return lines <= kMostLines && corners + n <= kMostCorners;
        };
        for (const std::vector<int> &s : strips[h]) {
            if (!fits(s, 0, std::min<std::size_t>(s.size(), 5))) close();
            for (std::size_t i = 0; i < s.size(); ++i) {
                if (i >= 2 && !fits(s, i, 1)) {
                    close();
                    put(s[i - 2], false), put(s[i - 1], false);
                }
                put(s[i], i >= 2);
            }
        }
        close();
    }
    while (out.size() % 4) out.push_back(0);
    return out;
}

struct Job {
    std::vector<std::vector<u32>> parts;  // in
    std::vector<float> bones;             // in: the lines of a pose, relative to the hips
    std::array<std::vector<std::vector<u32>>, kLevels> made;
    std::array<int, kLevels + 1> triangles{};
    bool good = false;
    std::atomic<bool> done{false};
};

void simplify(Job &job) {
    std::deque<Mesh> meshes;
    std::deque<Simplifier> parts;
    int all = 0, left = 0;
    for (const std::vector<u32> &part : job.parts) {
        if (!read(part, job.bones, meshes.emplace_back())) return;
        all += parts.emplace_back(meshes.back()).left();
    }
    job.triangles[0] = left = all;
    for (int l = 0; l < kLevels; ++l) {
        const int target = static_cast<int>(static_cast<float>(all) * kShare[l]);
        if (l)
            for (Simplifier &s : parts) s.loosen();
        while (left > target) {  // one purse for all the parts: what is missed least goes first, wherever it is
            Simplifier *best = nullptr;
            double least = 0;
            for (Simplifier &s : parts)
                if (const double c = s.next(); c >= 0 && (!best || c < least)) best = &s, least = c;
            if (!best) {
                if (l) break;
                for (Simplifier &s : parts) s.loosen();
                if (std::none_of(parts.begin(), parts.end(), [](Simplifier &s) { return s.next() >= 0; })) break;
                continue;
            }
            left -= best->left();
            best->step();
            left += best->left();
        }
        job.triangles[static_cast<std::size_t>(l) + 1] = left;
        for (const Mesh &m : meshes) job.made[static_cast<std::size_t>(l)].push_back(write(m));
    }
    job.good = true;
}

class Maker {  // one thread, one model after the other
public:
    static Maker &get() {
        static Maker *const maker = new Maker;
        return *maker;
    }
    void add(std::shared_ptr<Job> job) {
        {
            const std::lock_guard<std::mutex> hold(lock_);
            jobs_.push_back(std::move(job));
        }
        wake_.notify_one();
    }

private:
    Maker() {
        std::thread([this] {
            for (;;) {
                std::shared_ptr<Job> job;
                {
                    std::unique_lock<std::mutex> hold(lock_);
                    wake_.wait(hold, [this] { return !jobs_.empty(); });
                    job = std::move(jobs_.front());
                    jobs_.pop_front();
                }
                simplify(*job);
                job->done.store(true, std::memory_order_release);
            }
        }).detach();
    }
    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<std::shared_ptr<Job>> jobs_;
};

// ---- the game's side (its thread only)

struct Known {
    std::uint64_t print = 0;  // of the game's model, to see when another has taken its place
    std::shared_ptr<Job> job;
    std::array<u32, kLevels> at{};  // 0: not there
};
std::unordered_map<u32, Known> g_known;
u32 g_next = kRoom;
u32 g_run = 0;  // this run's number: a loaded state may bring the lighter models of another
std::array<std::uint8_t, kPeople> g_level{};
bool g_changed = false;

bool ram(u32 at, u32 bytes) { return at >= 0x00100000u && at < kRoom && bytes < 0x01000000u && !(at & 15u); }
bool ours(u32 at) { return at >= kRoom && at < kRoomEnd; }

std::uint64_t print_of(u32 model) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    const auto take = [&h](u32 at, u32 words) {
        for (u32 i = 0; i < words; ++i) h = (h ^ ld32(at + 4 * i)) * 0x100000001B3ull, h ^= h >> 29;
    };
    take(model, kModel / 4);
    const u32 list = ld32(model + 0xCu), parts = ld32(model + 0x78u);
    if (!ram(list, 0x100) || !parts || parts > 8) return 0;
    take(list, parts * 4);
    for (u32 p = 0; p < parts; ++p) {
        const u32 lines = ld32(list + 16 * p + 4), at = ld32(list + 16 * p + 8);
        if (!lines) continue;
        if (lines > 0xFFFFu || !ram(at, lines * 16)) return 0;
        take(at, 20), take(at + lines * 16 - 32, 8);
    }
    return h;
}

bool standing(const Known &k) {  // ours are still in memory as they were written
    for (const u32 at : k.at)
        if (!at || ld32(at + kModel) != kMark || ld32(at + kModel + 4) != g_run) return false;
    return true;
}

u32 room(u32 bytes) {
    bytes = (bytes + 15u) & ~15u;
    if (g_next + bytes > kRoomEnd) g_next = kRoom;
    const u32 at = g_next, end = at + bytes;
    for (auto &[model, k] : g_known)
        for (const u32 a : k.at)
            if (a && a >= at && a < end) st32(a + kModel, 0);  // its place is taken
    g_next = end;
    return at;
}

void place(u32 model, Known &k) {
    for (std::size_t l = 0; l < kLevels; ++l) {
        const auto &parts = k.job->made[l];
        const u32 many = static_cast<u32>(parts.size());
        std::size_t bytes = kModel + 16 + many * 16;
        for (const auto &p : parts) bytes += p.size() * 4;
        const u32 at = room(static_cast<u32>(bytes)), list = at + kModel + 16, from = ld32(model + 0xCu);
        for (u32 i = 0; i < kModel; i += 4) st32(at + i, ld32(model + i));
        st32(at + 0xCu, list);
        st32(at + kModel, kMark), st32(at + kModel + 4, g_run), st32(at + kModel + 8, model), st32(at + kModel + 12, 0);
        u32 data = list + many * 16;
        for (u32 p = 0; p < many; ++p) {
            st32(list + 16 * p, ld32(from + 16 * p));
            st32(list + 16 * p + 4, static_cast<u32>(parts[p].size() / 4));
            st32(list + 16 * p + 8, data);
            st32(list + 16 * p + 12, ld32(from + 16 * p + 12));
            for (const u32 w : parts[p]) st32(data, w), data += 4;
        }
        k.at[l] = at;
    }
}

float real(u32 at) { return as_float(ld32(at)); }

// The model's lighter ones, or nullptr while there are none.
const Known *lighter_of(u32 model, u32 person) {
    if (!ram(model, kModel)) return nullptr;
    const std::uint64_t print = print_of(model);
    if (!print) return nullptr;
    Known &k = g_known[model];
    if (k.print != print) k = {}, k.print = print;
    if (k.at[0]) {
        if (standing(k)) return &k;
        place(model, k);
        return &k;
    }
    if (k.job) {
        if (!k.job->done.load(std::memory_order_acquire) || !k.job->good) return nullptr;
        place(model, k);
        static const bool log = std::getenv("PS2_DETAIL") != nullptr;
        const auto &t = k.job->triangles;
        if (log) std::fprintf(stderr, "[lighter] model %X: %d triangles, lighter ones %d, %d, %d; memory up to %X\n", model, t[0], t[1], t[2], t[3], g_next);
        return &k;
    }
    // The pose this person has now shows how the pieces hang together. The lines stand 256 to a DMA tag.
    const u32 bones = kBones + kBonesSize * ld8(person + 0x20Eu), pose = ld32(bones + 8), many = ld16(bones + 0x1Eu) * 4u;
    if (!ram(pose, many * 16 + 64) || !many || many > 1024) return nullptr;
    auto job = std::make_shared<Job>();
    job->bones.resize(many * 4u);
    for (u32 i = 0; i < many * 4; ++i) job->bones[i] = real(pose + 16 * (1 + i / 4 + i / 1024) + 4 * (i & 3u));
    for (u32 b = 0; b < many; b += 4)
        for (u32 a = 0; a < 3; ++a) {
            float &v = job->bones[(b + 3) * 4 + a];
            v -= real(person + 4 * a);
            if (!std::isfinite(v) || std::fabs(v) > 2000) return nullptr;  // not placed yet
        }
    const u32 list = ld32(model + 0xCu), parts = ld32(model + 0x78u);
    for (u32 p = 0; p < parts; ++p) {
        const u32 lines = ld32(list + 16 * p + 4), at = ld32(list + 16 * p + 8);
        std::vector<u32> words(lines * 4);
        for (u32 i = 0; i < lines * 4; ++i) words[i] = ld32(at + 4 * i);
        job->parts.push_back(std::move(words));
    }
    k.job = job;
    Maker::get().add(std::move(job));
    return nullptr;
}

}  // namespace

int detail() { return g_detail.load(std::memory_order_relaxed); }
void set_detail(int kind) { g_detail.store(std::clamp(kind, 0, 3), std::memory_order_relaxed); }

int eased() { return g_ease; }

// A frame has 16.7 ms. The game runs slower when one of the threads or the graphics card needs more, so the detail goes down a step shortly before that, and up again
// once there is so much room that the fuller models fit as well. Each time that was wrong it waits longer before it tries again.
void load(double busiest) {
    static const bool on = [] { const char *v = std::getenv("PS2_EASE"); return !v || *v != '0'; }();
    static double sum = 0;
    static int frames = 0, over = 0, calm = 0, patience = 120, since_up = 1 << 20, rest = 0;
    if (!on) return;
    since_up = std::min(since_up + 1, 1 << 20);
    if (rest > 0) {  // the step before has not shown yet: pictures are under way, models being made
        --rest;
        return;
    }
    sum += std::min(busiest, 40.0);
    over += busiest > 15.2;
    if (++frames < 12) return;
    const double mean = sum / frames;
    const bool behind = over >= 9;  // (a long frame or two are a hitch, not a crowd)
    sum = 0, frames = 0, over = 0;
    g_warm = g_crowd >= 40 && (mean > 11 || g_ease);
    if (g_crowd >= 40 && behind) {
        calm = 0;
        if (g_ease >= 3) return;
        g_ease = std::max(g_ease, detail()) + (mean > 22 ? 2 : 1);
        if (g_ease > 3) g_ease = 3;
        if (since_up < 900) patience = std::min(patience * 2, 7200);
        rest = 36;
    } else if (g_ease && (mean < 8.5 || g_crowd < 40)) {
        calm += 12;
        if (calm < (g_crowd < 40 ? 60 : patience)) return;
        calm = 0;
        if (--g_ease <= detail()) g_ease = 0;
        since_up = 0;
        rest = 24;
    } else {
        calm = 0;
    }
    if (since_up > 7200) patience = 120;
}

void before_people(u32 camera) {
    static const int asked = [] { const char *v = std::getenv("PS2_DETAIL"); return v ? std::atoi(v) : -1; }();
    after_people();  // (a state saved in the middle of it)
    const int kind = std::max(asked >= 0 ? asked : detail(), g_ease);
    const u32 slots = ld32(kGp - 0x7740u), people = ld32(kGp - 0x78BCu);
    g_crowd = 0;
    if (slots >= 0x00100000u)
        for (u32 n = 0; n < kMen; ++n) g_crowd += (ld32(slots + n * kSlotSize + 0x398u) >> 16 & 0xFFu) == 1u;
    if ((!kind && !g_warm) || !camera || slots < 0x00100000u || people < 0x00100000u) return;
    if (!g_run) g_run = static_cast<u32>(std::hash<std::thread::id>{}(std::this_thread::get_id()) * 0x9E3779B1u ^ static_cast<u32>(std::time(nullptr))) | 1u;
    float m[16];
    for (u32 i = 0; i < 16; ++i) m[i] = real(camera + 4 * i);
    // How many dots across a unit is, one unit away: the part of the matrix's first column that is square to the way the camera looks (the rest is the picture's middle).
    const float look = m[3] * m[3] + m[7] * m[7] + m[11] * m[11], along = m[0] * m[3] + m[4] * m[7] + m[8] * m[11];
    const float across = look > 0 ? std::sqrt(std::max(m[0] * m[0] + m[4] * m[4] + m[8] * m[8] - along * along / look, 0.0f)) * 180 : 0;
    if (!(across > 0)) return;
    for (u32 n = 0; n < kMen; ++n) {
        const u32 slot = slots + n * kSlotSize, word = ld32(slot + 0x398u), who = word & 0xFFFFu;
        if ((word >> 16 & 0xFFu) != 1u || who >= kPeople) continue;
        const u32 person = people + who * kPersonSize;
        const float x = real(person), y = real(person + 4), z = real(person + 8), w = x * m[3] + y * m[7] + z * m[11] + m[15];
        const float tall = w > 1 ? across / w : 1e6f;
        int level = 0;
        while (who >= 2 && level < kLevels && tall < kHeight[kind][level] * (g_level[who] > level ? 1.1f : 1.0f)) ++level;
        g_level[who] = static_cast<std::uint8_t>(level);
        const u32 model = ld32(slot + 8);
        const Known *k = lighter_of(model, person);  // (asked for near ones too: made before they are needed; the players, 0 and 1, are always in full)
        if (!level || !k) continue;
        st32(slot + 8, k->at[static_cast<std::size_t>(level) - 1]);
        g_changed = true;
    }
    static const bool log = std::getenv("PS2_DETAIL") != nullptr;
    static u32 said = 0;
    if (log && said++ % 120 == 0) {
        int count[kLevels + 1] = {}, all = 0;
        for (u32 n = 0; n < kPeople; ++n) {
            const u32 word = ld32(slots + n * kSlotSize + 0x398u);
            if ((word >> 16 & 0xFFu) == 1u && (word & 0xFFFFu) < kPeople) ++count[g_level[word & 0xFFFFu]], ++all;
        }
        std::fprintf(stderr, "[lighter] %d in slots: %d in full, %d, %d, %d lighter; a man 1000 units off is %.0f dots high\n", all, count[0], count[1], count[2], count[3], across / 1000);
    }
}

void after_people() {
    static bool first = true;
    if (!g_changed && !first) {
        // a state may have been loaded that was saved while ours were in the slots
        const u32 slot = ld32(kGp - 0x7740u);
        static u32 turn = 0;
        if (slot < 0x00100000u || !ours(ld32(slot + (turn++ % kPeople) * kSlotSize + 8))) return;
    }
    const u32 slots = ld32(kGp - 0x7740u);
    if (slots < 0x00100000u || slots > 0x0FF00000u) return;
    first = g_changed = false;
    for (u32 n = 0; n < kPeople; ++n) {
        const u32 at = slots + n * kSlotSize + 8, model = ld32(at);
        if (ours(model) && ld32(model + kModel) == kMark) st32(at, ld32(model + kModel + 8));
    }
}

}  // namespace ps2::lighter
