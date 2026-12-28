// Part of gpu.cpp, before draw(): the triangles of the people, made ready by the helpers (people.inl, Crew).
//
// A big crowd sends 150000 triangles a picture. draw() takes them one by one: works out the edges, throws away what touches no sample, looks up
// what is metal, notes the triangle for the shadows. Nearly all of it hangs on the triangle alone, so for the strips of the people (gs.cpp hands
// a whole one over, crowd_strip) this thread only does what hangs on the order: which setup, which batch. The corners go into a chunk, and
// helpers do the rest of it. A chunk learns from the one before it where its first shape belongs, so the records come out in the same places
// with the same words as from draw().
//
// crowd_settle() waits for all of them: before anything that looks at the open batch's shapes or its box. Where only the box matters, the whole
// scissor stands in for it (crowd_ranges), and nobody waits. Whatever is not a plain textured strip goes to draw() as ever.
namespace {

struct CrowdStrip {
    std::uint32_t setup = 0, scissor_x = 0, scissor_y = 0, corners = 0;
    int ofx = 0, ofy = 0;
    std::uint32_t source = 0;  // the first corner's number (tape.inl), 0: none has one
    std::uint64_t tex0 = 0;
    std::uint32_t zbp = 0, fbw = 0, zpsm = 0;
    const std::uint8_t *metal = nullptr;
    std::uint8_t half = 0, fog = 0;
    bool smooth = false, own_fog = false, person = false, depth = false, shifts = false, list = false;  // list: three corners for each triangle, not a strip
};
struct CrowdChunk {
    std::vector<CrowdStrip> strips;
    std::unique_ptr<std::uint8_t[]> corners;  // 48 bytes each, as they came: s t q, colour, x y z fog
    std::size_t used = 0, room = 0, most = 0;
    const CrowdChunk *before = nullptr;
    std::uint32_t *sides = nullptr;   // of a tape: what goes beside the shapes (Shapes::side)
    std::uint32_t *shapes = nullptr;  // where the open batch's records are, and the people's list
    PersonTri *people = nullptr;
    // what comes of it
    std::size_t shapes_to = 0, people_to = 0;  // after the last of this chunk; good once `counted`
    std::atomic<int> counted{0}, done{0};
    int box[4] = {};
    PageMask pages;
    std::uint64_t drawn = 0, skipped[3] = {};  // skipped: corners that end no triangle, XYZF and XYZ; then all the others

    void work();
};
struct Crowd {
    std::vector<std::unique_ptr<CrowdChunk>> chunks;
    std::size_t sent = 0;  // chunks handed over since the last settling
    CrowdChunk *open = nullptr;
    std::size_t most = 0;                     // no more shapes than this may come of them
    int box[4] = {1 << 30, 1 << 30, -1, -1};  // the scissors of the strips under way
    CrowdChunk start;                         // stands before the first
    std::size_t ready = 0;                    // chunks known to be done, for the tile lists
    std::uint32_t fed = 0;
} g_crowd;

void CrowdChunk::work() {
    static thread_local std::vector<Vertex> v;
    static thread_local std::vector<std::uint32_t> records;
    static thread_local std::vector<PersonTri> seen;
    static thread_local std::vector<std::uint32_t> beside;
    if (records.size() < (most + 1) * kPrimWords) records.resize((most + 1) * kPrimWords);
    if (seen.size() < most + 1) seen.resize(most + 1);
    if (sides && beside.size() < (most + 1) * 4) beside.resize((most + 1) * 4);
    std::uint32_t *out = records.data(), *side = beside.data();
    std::size_t men = 0;
    drawn = skipped[0] = skipped[1] = skipped[2] = 0;
    pages = {};
    box[0] = box[1] = 1 << 30, box[2] = box[3] = -1;
    const float samples = static_cast<float>(g_scale);
    const std::uint8_t *from = corners.get();
    for (const CrowdStrip &s : strips) {
        if (v.size() < s.corners) v.resize(s.corners);
        for (std::uint32_t i = 0; i < s.corners; ++i, from += 48) {
            std::uint32_t w[12];
            std::memcpy(w, from, 48);
            Vertex &p = v[i];
            std::memcpy(&p.s, w, 8);
            std::memcpy(&p.q, w + 2, 4);
            p.r = static_cast<std::uint8_t>(w[4]), p.g = static_cast<std::uint8_t>(w[5]), p.b = static_cast<std::uint8_t>(w[6]), p.a = static_cast<std::uint8_t>(w[7]);
            p.x = w[8] & 0xFFFFu, p.y = w[9] & 0xFFFFu;
            p.z = s.own_fog ? (w[10] >> 4) & 0xFFFFFFu : w[10];
            p.last(s.own_fog ? static_cast<std::uint8_t>(w[11] >> 4) : s.fog, s.source ? s.source + i : 0u);
            if (w[11] >> 15 & 1u) {  // ends no triangle
                ++skipped[s.own_fog ? 0 : 1];
                continue;
            }
            ++skipped[2];
            if (s.list ? i % 3 != 2 : i < 2) continue;
            ++drawn;
            const Vertex *t = v.data() + (i - 2);
            if (s.person && person_of(seen[men], t, s.tex0)) ++men;
            int b[4];
            if (!prim_setup::triangle(out, b, t, s.ofx, s.ofy, samples, s.scissor_x, s.scissor_y, false, s.smooth)) continue;
            const bool moves = sides && tape_reach(side, b, t, 3, false, s.shifts, s.ofx, s.ofy, s.scissor_x, s.scissor_y);
            if (b[0] > b[2] || b[1] > b[3]) continue;
            if (s.depth) add_pages(pages, s.zbp, s.fbw, s.zpsm, b[0], b[1], b[2], b[3]);
            if (sides) {
                if (moves) out[1] |= kMoves;
                else side[0] = side[1] = side[2] = side[3] = 0;
                side += 4;
            }
            if (s.metal) out[1] |= fx_metal_at(t, s.tex0, s.metal, s.half) << 16;
            out[0] = s.setup;
            out[2] = static_cast<std::uint32_t>(b[0]) | static_cast<std::uint32_t>(b[1]) << 16;
            out[3] = static_cast<std::uint32_t>(b[2]) | static_cast<std::uint32_t>(b[3]) << 16;
            out += kPrimWords;
            box[0] = std::min(box[0], b[0]), box[1] = std::min(box[1], b[1]), box[2] = std::max(box[2], b[2]), box[3] = std::max(box[3], b[3]);
        }
    }
    const std::size_t words = static_cast<std::size_t>(out - records.data());
    before->counted.wait(0, std::memory_order_acquire);  // (it was begun before this one, so it comes)
    const std::size_t shape = before->shapes_to, man = before->people_to;
    shapes_to = shape + words / kPrimWords, people_to = man + men;
    counted.store(1, std::memory_order_release);
    counted.notify_all();
    if (words) std::memcpy(shapes + shape * kPrimWords, records.data(), words * 4);
    if (words && sides) std::memcpy(sides + shape * 4, beside.data(), words / kPrimWords * 16);
    if (men) std::memcpy(static_cast<void *>(people + man), seen.data(), men * sizeof(PersonTri));
    done.store(1, std::memory_order_release);
    done.notify_all();
}

void crowd_send() {
    Crowd &c = g_crowd;
    CrowdChunk *const k = c.open;
    if (!k) return;
    c.open = nullptr;
    ++c.sent;
    Crew::get().add([k] { k->work(); });
}

// The tile lists of what is ready can be begun (as draw() does it).
void crowd_feed(std::uint32_t shapes) {
    shapes &= ~(tiles::kStreamStep - 1);
    if (shapes <= g_crowd.fed) return;
    g_crowd.fed = shapes;
    Batch &b = g_batch;
    if (g_stream) tiles::feed(g_stream, b.prims.data(), shapes);
    else if (b.route != 1 && !card_likely() && tiles_to_helper() && tiles::backlog() < tiles::kMaxBacklog) g_stream = tiles::open(b.prims.data(), shapes);
}

void crowd_settle_now() {
    Crowd &c = g_crowd;
    crowd_send();
    for (std::size_t i = 0; i < c.sent; ++i) {
        CrowdChunk &k = *c.chunks[i];
        while (!k.done.load(std::memory_order_acquire))
            if (!Crew::get().help()) k.done.wait(0, std::memory_order_acquire);
    }
    Batch &b = g_batch;
    for (std::size_t i = 0; i < c.sent; ++i) {
        const CrowdChunk &k = *c.chunks[i];
        b.minx = std::min(b.minx, k.box[0]), b.miny = std::min(b.miny, k.box[1]), b.maxx = std::max(b.maxx, k.box[2]), b.maxy = std::max(b.maxy, k.box[3]);
        for (int n = 0; n < 8; ++n) b.zpages.bits[n] |= k.pages.bits[n];
        ps2::gs::count_strips(k.drawn, k.skipped);
    }
    const CrowdChunk &last = *c.chunks[c.sent - 1];
    b.prims.words.used = b.prims.begin + last.shapes_to * kPrimWords;
    b.shape_count = static_cast<std::uint32_t>(last.shapes_to);
    g_people_now->count = last.people_to;
    c.sent = 0, c.most = 0, c.ready = 0;
    c.box[0] = c.box[1] = 1 << 30, c.box[2] = c.box[3] = -1;
    g_crowd_busy = false;
    crowd_feed(b.shape_count);
}

// All the open batch can have drawn on, with what is under way and `more`: never less than that.
void crowd_ranges(Range &fb, Range &z, const int (&more)[4]) {
    const Batch &b = g_batch;
    const Crowd &c = g_crowd;
    const int x0 = std::min({b.minx, c.box[0], more[0]}), y0 = std::min({b.miny, c.box[1], more[1]}), x1 = std::max({b.maxx, c.box[2], more[2]}), y1 = std::max({b.maxy, c.box[3], more[3]});
    fb = region(b.fbp, b.fbw, b.fpsm, x0, y0, x1, y1), z = region(b.zbp, b.fbw, b.zpsm, x0, y0, x1, y1);
}

// Whether an upload to `r` can go before the batch without waiting for what is under way.
bool crowd_clear_of(const Range &r, bool clut) {
    Range fb, z;
    crowd_ranges(fb, z, {1 << 30, 1 << 30, -1, -1});
    if (fb.overlaps(r.lo, r.hi) || z.overlaps(r.lo, r.hi)) return false;
    if (!clut)
        for (const Range &t : g_batch_reads)
            if (t.overlaps(r.lo, r.hi)) return false;
    return true;
}

}  // namespace

// A strip or list of triangles from its first corner on (gs.cpp), `corners` of 48 bytes. False: nothing was done, draw() has to have it.
bool crowd_strip(const State &st, const std::uint8_t *data, std::uint32_t corners, bool own_fog) {
    static const bool on = os::env("PS2_CROWD") != "0" && Crew::get().hands() >= 2;
    static const std::uint32_t least = [] { const std::string v = os::env("PS2_CROWD_LEAST"); return v.empty() ? 3u : static_cast<std::uint32_t>(std::max(3, std::atoi(v.c_str()))); }();
    const bool people = g_fx_people || g_up_people;  // what is drawn is noted as a person then
    if (!on || corners < least || corners > 1000 || ((st.prim & 7u) != 4u && ((st.prim & 7u) != 3u || corners % 3)) || g_live || stat::g_on || g_batch_log || g_exact.pending_valid || g_exact.state == 1) return false;
    if (g_image.active && !g_image.pending.empty()) return false;
    Batch &b = g_batch;
    if (b.prims.empty()) return false;
    std::uint64_t attr = st.prim;
    if (!(st.prmodecont & 1u)) attr = (st.prim & 7u) | (st.prmode & ~7ull);
    const Context &c = st.ctx[(attr >> 9) & 1u];
    if (fx_blob(st, attr)) return false;
    refresh_setup(st, attr);
    SetupCache &cache = g_setup_cache;
    const std::uint32_t *setup = cache.setup, flags = cache.flags;
    if ((flags & (2u | 16u)) != 2u || cache.mip_top || cache.mip[0] || (g_scale > 1 && !(flags & 16384u)) || b.key != cache.key || b.route) return false;
    // as in draw(): what the shapes can write
    const bool zte = flags & 512u, ate = flags & 64u, base_z = zte && !(flags & 32u);
    const std::uint32_t atst = setup[7] & 7u, afail = (setup[7] >> 4) & 3u, ztst = (setup[7] >> 8) & 3u;
    const bool z_possible = !(zte && ztst == 0u), can_pass = !ate || atst != 0u, can_fail = ate && atst != 1u;
    const bool may_write_z = z_possible && base_z && (can_pass || (can_fail && afail == 2u));
    const bool colour_alone = z_possible && ((can_pass && !base_z) || (can_fail && (afail == 1u || afail == 3u)));  // without its depth
    // the sheet is no place that is being drawn on
    const int scissor[4] = {static_cast<int>(setup[10] & 0xFFFFu), static_cast<int>(setup[11] & 0xFFFFu), std::min(static_cast<int>(setup[10] >> 16), 2047), std::min(static_cast<int>(setup[11] >> 16), 2047)};
    if (scissor[0] > scissor[2] || scissor[1] > scissor[3]) return false;
    Range fb, z;
    crowd_ranges(fb, z, scissor);
    if (cache.tex.overlaps(fb.lo, fb.hi) || cache.tex.overlaps(z.lo, z.hi)) return false;
    if (colour_alone && fb.overlaps(z.lo, z.hi)) return false;
    if (g_scale > 1) {
        const int w = std::max(1 << (setup[15] & 0xFFu), static_cast<int>(setup[18] >> 16) + 1), h = std::max(1 << (setup[15] >> 8), static_cast<int>(setup[19] >> 16) + 1);
        if (rendered(pages(setup[12], setup[13], setup[14], 0, 0, w - 1, h - 1))) return false;
    }
    Crowd &q = g_crowd;
    const bool list = (st.prim & 7u) == 3u;
    const std::uint32_t most = list ? corners / 3 : corners - 2;
    if (b.shape_count + q.most + most >= 65535) {
        crowd_settle();
        if (b.shape_count + most >= 65535) return false;
    }
    // room for all of them, where nothing moves any more while the helpers write
    const auto room = [&] { return b.prims.words.used + (q.most + most) * kPrimWords <= b.prims.words.capacity && g_people_now->count + q.most + most <= g_people_now->list.size(); };
    if (!room()) {
        crowd_settle();
        People &men = *g_people_now;
        if (men.count > 300000) return false;
        if (b.prims.words.used + 65536 * kPrimWords > b.prims.words.capacity) b.prims.grow(65536 * kPrimWords);
        if (g_writing) b.prims.side_room();
        if (men.count + 65536 > men.list.size()) men.list.resize(std::max<std::size_t>(men.list.size() * 2, men.count + 131072));
    }

    if (!g_crowd_busy) {
        g_crowd_busy = true;
        q.start.shapes_to = b.shape_count, q.start.people_to = g_people_now->count;
        q.start.counted.store(1, std::memory_order_relaxed);
        q.fed = b.shape_count & ~(tiles::kStreamStep - 1);
    }
    b.zte = b.zte || zte;
    b.zwrite = b.zwrite || may_write_z;
    b.fb_writes_upper = b.fb_writes_upper || (b.fpsm != PSMCT24 && !(b.fpsm == PSMCT32 && (setup[4] & 0xFF000000u) == 0xFF000000u));
    std::uint32_t mine = static_cast<std::uint32_t>(b.setups.size() / kSetupWords) - 1;
    if (b.setup_serial != cache.serial) {
        if (std::memcmp(b.setups.data() + mine * kSetupWords, setup, kSetupWords * 4) != 0 || std::memcmp(b.mips.data() + mine * kMipWords, cache.mip, kMipWords * 4) != 0) {
            ++mine;
            b.setups.insert(b.setups.end(), setup, setup + kSetupWords);
            b.mips.insert(b.mips.end(), cache.mip, cache.mip + kMipWords);
        }
        b.setup_serial = cache.serial;
        b.setup_mip_mask = 0;
    }
    if (!(b.setup_mip_mask & 1u)) {
        b.setup_mip_mask |= 1u;
        bool known = false;
        for (const Range &t : g_batch_reads) known = known || (t.lo <= cache.tex.lo && cache.tex.hi <= t.hi);
        if (!known) g_batch_reads.push_back(cache.tex);
    }

    if (!q.open) {
        if (q.chunks.size() <= q.sent) q.chunks.push_back(std::make_unique<CrowdChunk>());
        CrowdChunk &k = *(q.open = q.chunks[q.sent].get());
        k.strips.clear();
        k.used = 0, k.most = 0;
        k.before = q.sent ? q.chunks[q.sent - 1].get() : &q.start;
        k.shapes = b.prims.data(), k.sides = g_writing ? b.prims.sides() : nullptr, k.people = g_people_now->list.data();
        k.counted.store(0, std::memory_order_relaxed), k.done.store(0, std::memory_order_relaxed);
    }
    CrowdChunk &k = *q.open;
    const std::size_t bytes = static_cast<std::size_t>(corners) * 48;
    if (k.used + bytes > k.room) {
        const std::size_t larger = std::max<std::size_t>(k.room * 2, 96 * 1024);
        auto bigger = std::make_unique_for_overwrite<std::uint8_t[]>(larger);
        if (k.used) std::memcpy(bigger.get(), k.corners.get(), k.used);
        k.corners = std::move(bigger), k.room = larger;
    }
    std::memcpy(k.corners.get() + k.used, data, bytes);
    k.used += bytes, k.most += most, q.most += most;
    CrowdStrip s;
    s.setup = mine, s.scissor_x = setup[10], s.scissor_y = setup[11], s.corners = corners;
    s.ofx = static_cast<int>(c.xyoffset & 0xFFFFu), s.ofy = static_cast<int>((c.xyoffset >> 32) & 0xFFFFu);
    if (g_up_moving) s.shifts = up_shift(setup, flags, s.ofx, s.ofy) && g_writing;
    s.source = g_source;
    s.tex0 = c.tex0;
    s.zbp = b.zbp, s.fbw = b.fbw, s.zpsm = b.zpsm;
    if (g_fx_metal && g_fx_people) s.metal = fx_metal_sheet(c.tex0, flags, s.half);
    s.fog = static_cast<std::uint8_t>(st.fog >> 56);
    s.smooth = flags & 1u, s.own_fog = own_fog, s.depth = may_write_z, s.list = list;
    s.person = people && !(c.zbuf >> 32 & 1u) && (c.test & 0x3FFFu) != 0x1FF9u;
    k.strips.push_back(s);
    for (std::size_t i = 0; i < 2; ++i) q.box[i] = std::min(q.box[i], scissor[i]), q.box[i + 2] = std::max(q.box[i + 2], scissor[i + 2]);
    if (k.most >= 1024) {
        crowd_send();
        std::uint32_t shapes = 0;
        while (q.ready < q.sent && q.chunks[q.ready]->done.load(std::memory_order_acquire)) shapes = static_cast<std::uint32_t>(q.chunks[q.ready++]->shapes_to);
        if (shapes) crowd_feed(shapes);
    }
    return true;
}
