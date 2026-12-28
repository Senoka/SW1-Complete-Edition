// Part of gpu.cpp, after effects(): what gs/between.inl asks of the tape (tape.inl).

// What a tape still to be played needs stays where it is.
static void tape_hold() {
    g_hold = ~0ull;
    for (const Tape *k : {g_writing, g_paused, g_ready, g_played})
        if (k) g_hold = std::min(g_hold, k->serial);
}

// From here to tape_end() nothing is drawn, only kept; the picture before may still be played meanwhile, from tape_pause() to tape_resume(). `from`: x w, y w, z w, w
// of each corner in the picture before. False: not possible now.
bool tape_begin(bool looks_back, const TapeCorner *corners, const float *from, std::uint32_t count) {
    static const bool off = os::env("PS2_TAPE") == "0";
    if (off || !g_tape_mix || g_writing || g_paused || g_ready || g_mode == Mode::off || hw::enabled() || g_live || hwcache::g_on || g_bench.configured || g_profile_out || !count || count >= kTapeNumber)
        return false;
    flush_all();
    submit(nullptr);  // (what is still to be drawn is no part of it)
    Tape &k = g_played == &g_tapes[0] ? g_tapes[1] : g_tapes[0];
    if (k.submits == g_submits) post::drain();  // (the submit thread may still read what it holds)
    for (std::size_t i = 0; i < k.used; ++i)
        for (FxJob &f : k.lots[i]->fx)
            if (f.people) f.people->pieces.wait();
    k.used = 0, k.plays = 0, k.cameras = 0, k.palettes = 0, k.before = 0, k.submits = 0;
    k.corners = corners, k.from = from, k.count = count, k.looks_back = looks_back, k.scale = g_scale;
    k.palette = g_clut_slot, k.serial = g_serial;
    g_writing = &k;
    tape_hold();
    g_shapes.side_room();
    return true;
}
void tape_pause() {
    if (!g_writing) return;
    flush_all();
    if (!g_commands.empty()) tape_keep();
    g_paused = g_writing, g_writing = nullptr;
}
void tape_resume() {
    if (g_paused) g_writing = g_paused, g_paused = nullptr;
}

void tape_end() {
    flush_all();
    if (!g_commands.empty()) tape_keep();
    g_ready = g_writing;
    g_writing = nullptr;
    static const bool tell = !os::env("PS2_TAPE_STAT").empty();
    static std::uint32_t told = 0;
    if (tell && told++ % 20 == 0) {
        std::size_t shapes = 0, moving = 0, batches = 0, commands = 0;
        for (std::size_t i = 0; i < g_ready->used; ++i) {
            const Lot &l = *g_ready->lots[i];
            shapes += l.shape_words / kPrimWords, batches += l.cards.size(), commands += l.commands.size();
            for (std::size_t s = 0; s < l.shape_words / kPrimWords; ++s) moving += (l.side.words[s * 4] | l.side.words[s * 4 + 1] | l.side.words[s * 4 + 2]) != 0;
        }
        std::fprintf(stderr, "[tape] frame %llu: %zu lots, %zu shapes (%zu move), %zu batches, %zu commands, %u palettes, %u cameras\n", static_cast<unsigned long long>(frame_count()), g_ready->used, shapes, moving, batches, commands, g_ready->palettes, g_ready->cameras);
    }
}

// The one written last is played from now on; without one, none is.
void tape_turn() {
    if (g_play.tape) submit(nullptr);
    g_played = g_ready, g_ready = nullptr;
    tape_hold();
}

// The picture at part `t` of the way from the one before, before whatever comes next. `last`: no other follows. `cameras`: for each effects() of it.
void tape_play(float t, bool last, const TapeCamera *cameras, std::size_t many) {
    if (!g_played || !g_played->used) return;
    if (g_play.tape) submit(nullptr);
    Tape &k = *g_played;
    Play p{&k, t, last, {g_up_side[0], g_up_side[1]}, 0, 0};
    // What one command list has room for (kFxSlots, card_batch)
    std::size_t effects = 0, batches = 0;
    const auto go = [&] {
        g_play = p;
        p.first = p.to;
        effects = batches = 0;
    };
    for (std::size_t i = 0; i < k.used; ++i) {
        Lot &l = *k.lots[i];
        for (FxJob &f : l.fx)
            if (f.raw) tape_effects(k, f, t, cameras, many);
        const std::size_t cards = std::max(l.cards.size(), l.on_card ? std::size_t{0} : std::size_t{1});
        if (p.to > p.first && (effects + l.fx.size() > kFxSlots || batches + cards > 96 || p.to - p.first >= kTapeLots)) go(), submit(nullptr);
        effects += l.fx.size(), batches += cards, p.to = i + 1;
    }
    go();
    k.before = t;
    ++g_picture_epoch;
}

// Nothing of what it was given is read any more after this.
void tape_rest() {
    if (g_play.tape) submit(nullptr);
    post::drain();
    g_played = nullptr;
    tape_hold();
}
// How long the graphics card works on a picture (smoothed), ms; 0: not known.
double picture_ms() { return g_picture_ms; }
bool scale_waits() { return std::clamp<std::uint32_t>(ps2::video_scale(), 1u, 4u) != g_scale; }
static void tape_forget() {  // the resolution changes: what was written is for the old one
    tape_rest();
    for (Tape &k : g_tapes) k.used = 0;
}
