// Part of gpu.cpp, before tape.inl and submit(): uploads that nobody reads.
// The games send a picture's textures one after the other to the same place of the console's memory, in menus every image on the page, for every picture anew. The card draws from copies of its
// own (card.inl), so what was written there is overwritten before anything looks at it; and at 2560 x 896 each texel is written sixteen times. So an upload is carried out only when something
// reads its pages before they are written over. What nobody has read by the end of a picture may wait for the next one (g_late), whose first upload mostly lies over it.
// PS2_LATE=0: every upload where it stands; =x: a fault for tests, nothing counts as read. PS2_LATE_STAT=1: how many there were.
// Pages are those of 8 KB. Everything that is not known exactly counts as read.

struct LateUpload {
    std::uint32_t rec[11];  // as queue_upload makes it; its bytes lie in the ring (g_cache), where they stay as long as it waits (g_late_from)
    PageMask touch, full;
    std::uint64_t born;
    std::uint32_t own = 0;  // or here, so many words: the small ones are not in the ring
    std::array<std::uint32_t, kCacheMinBytes / 4 + 2> words;
};
std::vector<LateUpload> g_late;
struct LateOk {  // around a submit after which nobody reads the memory itself
    LateOk() { g_late_ok = true; }
    ~LateOk() { g_late_ok = false; }
};
constexpr std::uint64_t kLateMost = 12;  // submits one may wait

// The pages an upload writes to, and those it writes whole
void late_pages(const std::uint32_t *q, PageMask &touch, PageMask &full) {
    touch = full = {};
    const std::uint32_t bp = q[0], bw = q[1], psm = q[2], x0 = q[3], y0 = q[4], rrw = q[5], done = q[6], pixels = q[7];
    if (!upload_in_squares(q)) {  // (it wraps around, or runs into the next row of pages)
        set_page_run(touch, 0, 512);
        return;
    }
    std::uint32_t pw, ph;
    page_size(psm, pw, ph);
    const std::uint32_t per_row = std::max<std::uint32_t>(1, bw * 64 / pw), end = x0 + rrw;
    const std::uint32_t whole0 = y0 + (done + rrw - 1) / rrw, whole1 = y0 + (done + pixels) / rrw;  // the rows written whole
    const bool words = !(bp & 31u) && psm != 0x01 && psm != 0x31 && psm != 0x1B && psm != 0x24 && psm != 0x2C;  // (those leave a part of each word as it was)
    for (std::uint32_t py = (y0 + done / rrw) / ph; py <= (y0 + (done + pixels - 1) / rrw) / ph; ++py)
        for (std::uint32_t px = x0 / pw; px <= (end - 1) / pw; ++px) {
            const std::uint32_t at = bp / 32 + px + py * per_row;
            set_page_run(touch, at & 511u, bp & 31u ? 2 : 1);
            if (words && px * pw >= x0 && (px + 1) * pw <= end && py * ph >= whole0 && (py + 1) * ph <= whole1) set_page_run(full, at & 511u, 1);
        }
}

// Whether its bytes can be kept until the next submit; those of a small one are taken along
bool late_keeps(LateUpload &u) {
    if (u.rec[10] & 0x80000000u) return true;
    const std::uint64_t words = (u.rec[9] + static_cast<std::uint64_t>(u.rec[7]) * (u.rec[10] & 0xFFu) + 31) / 32 + 1;  // (arena_append: one more than there are)
    if (words > u.words.size() || u.rec[8] + words > g_arena.size()) return false;
    u.own = static_cast<std::uint32_t>(words);
    std::memcpy(u.words.data(), g_arena.data() + u.rec[8], words * 4);
    return true;
}

// The command that carries out one upload that has waited
Command late_command(const LateUpload &u) {
    std::uint32_t q[11];
    std::memcpy(q, u.rec, sizeof q);
    if (u.own) q[8] = arena_append(u.words.data(), (u.own - 1) * 4);
    Command c{};
    c.pipeline = kUpload;
    const std::uint32_t first = q[6] / q[5], last = (q[6] + q[7] - 1) / q[5];
    if (g_upload_blocks && upload_in_squares(q)) {  // (emit_pre)
        const std::uint32_t bx0 = q[3] / 8, bx1 = (q[3] + q[5] - 1) / 8, by0 = (q[4] + first) / 8, by1 = (q[4] + last) / 8, squares = (bx1 - bx0 + 1) * (by1 - by0 + 1);
        std::uint32_t *r = g_arena.grow(16);
        std::memcpy(r, q, 11 * 4);
        r[11] = 0, r[12] = bx0, r[13] = by0, r[14] = bx1 - bx0 + 1, r[15] = 0;
        c.x = std::min(squares, 1024u), c.y = (squares + 1023) / 1024, c.param = push_params({static_cast<std::uint32_t>(r - g_arena.data()), 1, squares, 1});
    } else {
        std::uint32_t *r = g_arena.grow(12);
        std::memcpy(r, q, 11 * 4);
        r[11] = 0;
        const std::uint32_t groups = (q[7] + 63) / 64;
        c.x = std::min(groups, 1024u), c.y = (groups + 1023) / 1024, c.param = push_params({static_cast<std::uint32_t>(r - g_arena.data()), 1, q[7]});
    }
    const Range at = region(q[0], q[1], q[2], static_cast<int>(q[3]), static_cast<int>(q[4] + first), static_cast<int>(q[3] + q[5] - 1), static_cast<int>(q[4] + last));
    if (at.hi <= kMemorySize) c.lo = static_cast<std::uint32_t>(at.lo >> 13), c.hi = static_cast<std::uint32_t>((at.hi + 8191) >> 13);
    return c;
}

// Before a submit's shapes get their places (place_shapes): which of its uploads are carried out. An upload left out stays in the list with no work (x = 0): present() counts the commands.
void uploads_plan(bool may_wait) {
    static const bool off = os::env("PS2_LATE") == "0", blind = os::env("PS2_LATE") == "x", stat = !os::env("PS2_LATE_STAT").empty();
    static std::uint64_t seen = 0, gone = 0, waited = 0, told = 0;
    const auto any_upload = [] { return std::any_of(g_commands.begin(), g_commands.end(), [](const Command &c) { return c.pipeline == kUpload; }); };
    if (off || g_bench.configured || hw::enabled() || g_live || hwcache::g_on || g_tex_overrides_enabled || g_tex_dump_enabled || (g_late.empty() && !any_upload())) {
        g_reads.clear();
        return;
    }
    PageMask need, dead;  // going from the last command to the first: pages read later on before they are written over; pages written over first. Neither: nobody knows yet
    PageMask later;        // pages a later upload of this submit writes to: one that waited would come after it
    std::vector<LateUpload> wait;  // the last one first
    enum { kDo, kLeave, kWait };
    const auto judge = [&](const PageMask &touch, const PageMask &full, bool can_wait) {
        std::uint64_t wanted = 0, open = 0, passed = 0;
        for (int i = 0; i < 8; ++i) wanted |= touch.bits[i] & need.bits[i], open |= touch.bits[i] & ~dead.bits[i], passed |= touch.bits[i] & later.bits[i];
        const int way = wanted ? kDo : !open ? kLeave : can_wait && !passed ? kWait : kDo;
        for (int i = 0; i < 8; ++i) {
            if (way == kDo) {  // what it writes only in part has to be there before it
                const std::uint64_t part = touch.bits[i] & ~full.bits[i] & ~dead.bits[i];
                need.bits[i] |= part, later.bits[i] |= touch.bits[i];
            }
            if (way != kLeave) need.bits[i] &= ~full.bits[i], dead.bits[i] |= full.bits[i];
        }
        return way;
    };
    for (std::size_t at = g_commands.size(); at-- > 0;) {
        Command &c = g_commands[at];
        if (c.pipeline != kUpload) {
            PageMask reads;
            if (blind) continue;
            if (c.reads) reads = g_reads[c.reads - 1];
            else if (c.hi > c.lo) set_page_run(reads, c.lo, c.hi - c.lo);
            for (int i = 0; i < 8; ++i) need.bits[i] |= reads.bits[i], dead.bits[i] &= ~reads.bits[i];
            continue;
        }
        auto &p = g_param_records[c.param];
        const std::uint32_t count = p[1], stride = p[3] == 1u ? 16u : 12u;
        std::uint32_t *records = g_arena.data() + p[0];
        static std::vector<std::uint8_t> keep;
        keep.assign(count, 1);
        std::uint32_t kept = 0;
        for (std::uint32_t k = count; k-- > 0;) {
            LateUpload u;
            std::memcpy(u.rec, records + k * stride, sizeof u.rec);
            late_pages(u.rec, u.touch, u.full);
            u.born = g_serial;
            const int way = judge(u.touch, u.full, may_wait && wait.size() < 256 && late_keeps(u));
            if (way == kWait) wait.push_back(u);
            kept += keep[k] = way == kDo;
            ++seen, gone += way == kLeave, waited += way == kWait;
        }
        if (kept == count) continue;
        if (!kept) {
            c.x = 0, c.lo = c.hi = 0;
            continue;
        }
        std::uint32_t to = 0, total = 0;
        Range all;
        for (std::uint32_t k = 0; k < count; ++k) {
            const std::uint32_t work = (k + 1 < count ? records[(k + 1) * stride + 11] : p[2]) - records[k * stride + 11];
            if (!keep[k]) continue;
            std::uint32_t *r = records + to++ * stride;
            if (r != records + k * stride) std::memmove(r, records + k * stride, stride * 4);
            r[11] = total, total += work;
            const Range one = region(r[0], r[1], r[2], static_cast<int>(r[3]), static_cast<int>(r[4] + r[6] / r[5]), static_cast<int>(r[3] + r[5] - 1), static_cast<int>(r[4] + (r[6] + r[7] - 1) / r[5]));
            all.add(one.lo, one.hi);
        }
        p[1] = kept, p[2] = total;
        const std::uint32_t groups = stride == 16u ? total : (total + 63) / 64;
        c.x = std::min(groups, 1024u), c.y = (groups + 1023) / 1024;
        c.lo = 0, c.hi = 0x10000;
        if (all.hi <= kMemorySize) c.lo = static_cast<std::uint32_t>(all.lo >> 13), c.hi = static_cast<std::uint32_t>((all.hi + 8191) >> 13);
    }
    // Those that have waited stand before all of it
    std::vector<Command> first;
    for (std::size_t k = g_late.size(); k-- > 0;) {
        const LateUpload &u = g_late[k];
        const int way = judge(u.touch, u.full, may_wait && g_serial - u.born < kLateMost && wait.size() < 256);
        if (way == kWait) wait.push_back(u);
        else if (way == kDo) first.push_back(late_command(u));
        gone += way == kLeave;
    }
    if (!first.empty()) {
        g_commands.insert(g_commands.begin(), first.rbegin(), first.rend());
        for (CommandInfo &i : g_command_info) i.index += first.size();
    }
    g_late.assign(wait.rbegin(), wait.rend());
    g_late_from = ~0ull;
    for (const LateUpload &u : g_late)
        if (!u.own) g_late_from = std::min(g_late_from, u.born);
    g_reads.clear();
    if (stat && frame_count() >= told + 300) {
        std::fprintf(stderr, "[late] picture %llu: %llu uploads, %llu left out, %llu times one waited; %zu wait\n", static_cast<unsigned long long>(frame_count()), static_cast<unsigned long long>(seen),
                     static_cast<unsigned long long>(gone), static_cast<unsigned long long>(waited), g_late.size());
        told = frame_count(), seen = gone = waited = 0;
    }
}
