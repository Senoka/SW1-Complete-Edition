// Part of gpu.cpp, before submit(): a picture's work, kept and drawn several times (FPS UNLOCK, gs/between.inl).
//
// Working off what the game sent (corners to shapes, shapes to batches, batches to the card's commands) costs the drawing thread several ms, and a
// picture between two of the game's differs from it only in where the corners are. So it is done once, with nothing drawn (tape_begin to
// tape_end): what each submit() would have sent stays here, a Lot. Then it is played for each moment (tape_play): a small program on the
// card (kTapeShader) puts the corners of all shapes where they are by then, and the same commands follow. That costs this thread a few tenths of
// a ms, however many soldiers there are, and the shapes go to the card once.
//
// For that, each corner that moves has a number (Vertex::source): its place in the list of where the corners were in the picture before. Such
// shapes keep their three numbers beside them (Shapes::side), and all that is decided from a shape's box (batches, tile lists, what may be drawn
// together) is decided from the box of both its places: a straight line between two corners stays inside. What the box keeps out in both
// places is thrown away as ever. The last picture of the way is the game's own, bit for bit.

constexpr std::uint32_t kTapeNumber = 0x7FFFFFu, kTapeDeep = 1u << 23, kTapeShifts = 1u << 24;  // a corner's number + 1; it has a w (between.inl); drawn to the side (taa.inl)
constexpr const char *kTapeShader = R"(
struct Way { t: f32, shapes: u32, scale: i32, at: u32, side: vec2<i32>, own: u32, unused: u32 };
@group(0) @binding(0) var<uniform> way: Way;
@group(0) @binding(1) var<storage, read> sent: array<u32>;           // the shapes as the game has them, 28 words each (setup.hpp)
@group(0) @binding(2) var<storage, read> corners: array<vec4<u32>>;  // of each shape: its corners' numbers, the game's offset
@group(0) @binding(3) var<storage, read> was: array<vec4<f32>>;      // x w, y w, z w, w in the picture before
@group(0) @binding(4) var<storage, read_write> data: array<u32>;
const WORDS: u32 = 28u;
const NUMBER: u32 = 0x7FFFFFu;
const DEEP: u32 = 0x800000u;
const SHIFTS: u32 = 0x1000000u;
var<private> r: array<u32, 28>;

fn f(i: u32) -> f32 { return bitcast<f32>(r[i]); }
fn sixteenths(i: u32) -> vec2<i32> { return vec2<i32>(round(vec2<f32>(f(i), f(i + 1u)) * 16.0)); }
fn put(i: u32, v: vec2<i32>) {
    let p = vec2<f32>(v) * 0.0625;
    r[i] = bitcast<u32>(p.x);
    r[i + 1u] = bitcast<u32>(p.y);
}
fn flat_and_upright() -> bool {
    return f(25u) == 0.0 && f(26u) == 0.0 && (r[5] == r[7] || r[7] == r[9] || r[9] == r[5]) && (r[4] == r[6] || r[6] == r[8] || r[8] == r[4]);
}
fn inside(a: vec2<i32>, b: vec2<i32>, turn: i32) -> bool {
    let gx = (a.y - b.y) * turn;
    let gy = (b.x - a.x) * turn;
    return gx > 0 || (gx == 0 && gy > 0);
}

fn place(c: vec4<u32>) {
    let kind = r[1] & 0xFFu;
    if (kind == 3u) { return; }
    let off = vec2<i32>(i32(c.w & 0xFFFFu), i32(c.w >> 16u));
    var x: array<vec2<i32>, 3>;
    var z: array<u32, 3>;
    x[0] = sixteenths(4u);
    z[0] = r[24];
    if (kind == 1u) {
        x[1] = x[0] + sixteenths(6u);
        z[1] = r[24];
    } else {
        x[1] = sixteenths(6u);
        z[1] = r[24] + u32(i32(f(25u)));
    }
    x[2] = x[1];
    z[2] = z[1];
    if (kind == 0u) {
        x[2] = sixteenths(8u);
        z[2] = r[24] + u32(i32(f(26u)));
    }
    let number = c.xyz & vec3<u32>(NUMBER);
    let moves = way.own == 0u && any(number != vec3<u32>(0u));
    let upright = kind == 0u && flat_and_upright();
    if (moves) {
        for (var i = 0u; i < 3u; i++) {
            if (number[i] == 0u) { continue; }
            let deep = (c[i] & DEEP) != 0u;
            let at = 15u + 3u * i;
            let w = select(1.0, 1.0 / f(at + 2u), deep);
            let to = vec4<f32>(vec2<f32>(x[i] + off) * 0.0625 * w, f32(z[i]) * w, w);
            let from_there = was[number[i] - 1u];
            let here = from_there + (to - from_there) * way.t;
            let q = 1.0 / here.w;
            x[i] = vec2<i32>(floor(here.xy * q * 16.0 + 0.5)) - off;
            z[i] = u32(max(here.z * q + 0.5, 0.0));
            if (deep) {
                r[at] = bitcast<u32>(f(at) * w * q);
                r[at + 1u] = bitcast<u32>(f(at + 1u) * w * q);
                r[at + 2u] = bitcast<u32>(q);
            }
        }
        if (kind != 0u) { x[2] = x[1]; }
    }
    if ((c.x & SHIFTS) != 0u) {
        for (var i = 0u; i < 3u; i++) { x[i] += way.side; }
    }
    put(4u, x[0]);
    var none = false;
    if (kind == 0u) {
        put(6u, x[1]);
        put(8u, x[2]);
        if (moves) {
            let a = vec2<f32>(x[1] - x[0]) * 0.0625;
            let b = vec2<f32>(x[2] - x[0]) * 0.0625;
            let area = a.x * b.y - b.x * a.y;
            none = area == 0.0;
            r[10] = bitcast<u32>(select(1.0 / area, 0.0, none));
            let turn = select(-1, 1, area > 0.0);
            r[27] = select(0u, 1u, inside(x[1], x[2], turn)) | select(0u, 2u, inside(x[2], x[0], turn)) | select(0u, 4u, inside(x[0], x[1], turn));
            r[24] = z[0];
            r[25] = bitcast<u32>(f32(i32(z[1] - z[0])));
            r[26] = bitcast<u32>(f32(i32(z[2] - z[0])));
            if (!upright && flat_and_upright()) { r[1] |= 0x2000u; }  // by chance (kByChance)
        }
    } else if (kind == 1u) {
        put(6u, x[1] - x[0]);
        if (moves) { r[24] = z[1]; }
    } else {
        put(6u, x[1]);
        if (moves) {
            r[8] = u32(max(abs(x[1].x - x[0].x), abs(x[1].y - x[0].y))) >> 4u;
            r[24] = z[0];
            r[25] = bitcast<u32>(f32(i32(z[1] - z[0])));
        }
    }
    // the box: setup.hpp's and draw()'s rules in whole numbers, inside the one that holds both places
    let lo = min(min(x[0], x[1]), x[2]);
    let hi = max(max(x[0], x[1]), x[2]);
    var first = (lo + 15) >> vec2<u32>(4u);
    var last = ((hi + 15) >> vec2<u32>(4u)) - 1;
    if (kind == 0u) {
        first = max((lo * way.scale + 15) >> vec2<u32>(4u), vec2<i32>(0)) / way.scale;
    } else if (kind == 2u) {
        first = (lo >> vec2<u32>(4u)) - 1;
        last += 2;
    }
    first = max(first, vec2<i32>(i32(r[2] & 0xFFFFu), i32(r[2] >> 16u)));
    last = min(last, vec2<i32>(i32(r[3] & 0xFFFFu), i32(r[3] >> 16u)));
    if (none || any(first > last)) {  // nothing of it to be seen: a dot far beside every picture (a box is never empty)
        first = vec2<i32>(2047);
        last = first;
    }
    r[2] = u32(first.x) | u32(first.y) << 16u;
    r[3] = u32(last.x) | u32(last.y) << 16u;
}

@compute @workgroup_size(64)
fn put_shapes(@builtin(global_invocation_id) id: vec3<u32>) {
    let n = id.x + id.y * 65535u * 64u;
    if (n >= way.shapes) { return; }
    for (var i = 0u; i < WORDS; i++) { r[i] = sent[n * WORDS + i]; }
    let c = corners[n];
    if ((c.x | c.y | c.z) != 0u) {
        r[1] &= 0x7FFFFFFFu;
        place(c);
    }
    let to = way.at + n * WORDS;
    for (var i = 0u; i < WORDS; i++) { data[to + i] = r[i]; }
}
)";

struct Lot {  // what one submit() would have sent
    struct Room {
        WGPUBuffer buffer = nullptr;
        std::uint64_t size = 0;
    };
    std::vector<Command> commands;
    std::vector<std::array<std::uint32_t, kParamStride / 4>> records;
    std::vector<CardJob> cards;
    std::vector<FxJob> fx;
    Arena arena;
    Words shapes, side;
    std::size_t shape_words = 0;
    Room data, params, sent, corners;
    WGPUBindGroup group = nullptr, card_group = nullptr, mix = nullptr;
    std::uint64_t edition = 0;
    bool on_card = false;
};
struct Tape {
    std::vector<std::unique_ptr<Lot>> lots;
    std::size_t used = 0;
    Lot::Room was;
    const TapeCorner *corners = nullptr;  // the game's, and where they were (x w, y w, z w, w): between.inl's, as long as it is played
    const float *from = nullptr;
    std::uint32_t count = 0;
    bool looks_back = false;  // lays the picture before over itself (between.inl, work_off)
    int plays = 0;
    std::uint32_t cameras = 0, palettes = 0, scale = 0, palette = 0;  // (the slot of the palette it begins with)
    float before = 0;       // where the last picture shown was on the way
    std::uint64_t submits = 0;  // g_submits when it was last drawn
    std::uint64_t serial = 0;   // g_serial when it was begun
};
Tape g_tapes[2];
Tape *g_paused = nullptr, *g_ready = nullptr, *g_played = nullptr;  // written on later; written; on the screen
struct Play {
    Tape *tape = nullptr;
    float t = 1.0f;
    bool last = true;
    int side[2] = {};
    std::size_t first = 0, to = 0;  // the lots of this submit
} g_play;                           // the next submit() draws this before anything else
bool g_replay = false, g_leave_walls = false;  // while a lot's commands are carried out: it has been drawn before; hidden.inl is not asked
std::vector<PostWrite> g_tape_writes;          // what has to be on the card before the submit under way

WGPUBindGroupLayout g_tape_layout = nullptr;
WGPUComputePipeline g_tape_mix = nullptr;
WGPUBuffer g_tape_params = nullptr, g_tape_palette = nullptr;
constexpr std::uint32_t kTapeLots = 64, kTapeParams = 32;

void tape_make() {
    if (g_tape_layout) return;
    WGPUBindGroupLayoutEntry e[5];
    for (std::uint32_t i = 0; i < 5; ++i) {
        e[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        e[i].binding = i, e[i].visibility = WGPUShaderStage_Compute;
        e[i].buffer.type = !i ? WGPUBufferBindingType_Uniform : i == 4 ? WGPUBufferBindingType_Storage : WGPUBufferBindingType_ReadOnlyStorage;
        e[i].buffer.hasDynamicOffset = !i, e[i].buffer.minBindingSize = i ? 0 : kTapeParams;
    }
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = 5, ld.entries = e;
    g_tape_layout = wgpuDeviceCreateBindGroupLayout(g_device, &ld);
    WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pld.bindGroupLayoutCount = 1, pld.bindGroupLayouts = &g_tape_layout;
    const WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(g_device, &pld);
    WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
    source.code = view(kTapeShader);
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &source.chain;
    const WGPUShaderModule module = wgpuDeviceCreateShaderModule(g_device, &md);
    WGPUComputePipelineDescriptor cd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    cd.layout = layout, cd.compute.module = module, cd.compute.entryPoint = view("put_shapes");
    const std::uint32_t errors = g_errors;
    g_tape_mix = wgpuDeviceCreateComputePipeline(g_device, &cd);
    if (g_errors != errors) g_tape_mix = nullptr;
    wgpuShaderModuleRelease(module), wgpuPipelineLayoutRelease(layout);
    g_tape_palette = make_buffer(kClutEntries * 4, WGPUBufferUsage_CopySrc | WGPUBufferUsage_CopyDst);
    g_tape_params = make_buffer(kTapeLots * kParamStride, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
}

// ---- writing it

// draw() and the helpers (crowd.inl): a shape of `n` corners, some of which move. `box` becomes the one that holds both places; `side` is for
// Shapes::side. False: neither.
bool tape_reach(std::uint32_t *side, int *box, const Vertex *v, int n, bool line, bool shifts, int ofx, int ofy, std::uint32_t scissor_x, std::uint32_t scissor_y) {
    const std::uint32_t any = v[0].source() | v[1].source() | (n > 2 ? v[2].source() : 0u);
    if (!any && !shifts) return false;
    using prim_setup::vec::F4;
    using prim_setup::vec::I4;
    F4 low = {1e9f, 1e9f, 0, 0}, high = {-1e9f, -1e9f, 0, 0};
    const auto add = [&](F4 p) { low = prim_setup::vec::min4(low, p), high = prim_setup::vec::max4(high, p); };
    const F4 off = {static_cast<float>(ofx) * 0.0625f, static_cast<float>(ofy) * 0.0625f, 0, 0};
    for (int i = 0; i < 3; ++i) {
        side[i] = 0;
        if (i >= n) continue;
        const std::uint32_t s = side[i] = v[i].source();
        add(F4{static_cast<float>(v[i].x), static_cast<float>(v[i].y), 0, 0} * F4{0.0625f, 0.0625f, 0, 0} - off);
        if (!s) continue;
        F4 from;
        std::memcpy(&from, g_writing->from + static_cast<std::size_t>((s & kTapeNumber) - 1) * 4, 16);
        add(from / F4{from[3], from[3], 1, 1} - off);
    }
    if (shifts) side[0] |= kTapeShifts;
    side[3] = static_cast<std::uint32_t>(ofx) | static_cast<std::uint32_t>(ofy) << 16;
    const float more = (shifts ? 0.5625f : 0.0625f) + (line ? 1.0f : 0.0f), samples = static_cast<float>(g_scale);  // (a corner is put to a sixteenth)
    const auto whole = [](float x) { return static_cast<int>(std::clamp(x, -4096.0f, 8192.0f)); };
    box[0] = std::max({static_cast<int>(scissor_x & 0xFFFFu), 0, whole(std::floor(std::ceil((low[0] - more) * samples) / samples))});
    box[1] = std::max({static_cast<int>(scissor_y & 0xFFFFu), 0, whole(std::floor(std::ceil((low[1] - more) * samples) / samples))});
    box[2] = std::min({static_cast<int>(scissor_x >> 16), 2047, whole(std::ceil(high[0] + more)) - 1 + line});
    box[3] = std::min({static_cast<int>(scissor_y >> 16), 2047, whole(std::ceil(high[1] + more)) - 1 + line});
    return true;
}

// submit(), while a tape is written: nothing goes to the card.
void tape_keep() {
    finish_tiles(true);
    place_shapes();
    static const bool together = os::env("PS2_CARD_TOGETHER") != "0";
    card_plan(together);
    Tape &k = *g_writing;
    if (k.used == k.lots.size()) k.lots.push_back(std::make_unique<Lot>());
    Lot &l = *k.lots[k.used++];
    l.on_card = false;
    l.commands.clear(), l.records.clear(), l.cards.clear(), l.fx.clear(), l.arena.clear();
    l.shapes.used = l.side.used = 0;
    std::swap(l.commands, g_commands), std::swap(l.records, g_param_records), std::swap(l.cards, g_card_jobs), std::swap(l.fx, g_fx_jobs), std::swap(l.arena, g_arena);
    l.shape_words = g_shapes.begin;
    const std::size_t open = g_shapes.size();  // (the open batch's shapes stay)
    std::swap(l.shapes, g_shapes.words), std::swap(l.side, g_shapes.side);
    g_shapes.words.used = g_shapes.begin = 0;
    g_shapes.retired.clear();
    if (open) {
        g_shapes.append(l.shapes.data() + l.shape_words, open);
        g_shapes.side_room();
        std::memcpy(g_shapes.side.words.get(), l.side.words.get() + l.shape_words / kPrimWords * 4, open / kPrimWords * 16);
    }
    g_shapes.side_room();
    g_command_info.clear();
    g_decoded_used = 0;
    k.palettes += g_clut_loads;
    g_clut_loads = 0;
    ++g_lots;  // (what the textures of these lots lie in is not given away before the last picture: g_hold)
}

// ---- drawing it

bool tape_room(Lot::Room &r, std::uint64_t bytes, WGPUBufferUsage usage) {
    if (r.buffer && r.size >= bytes) return false;
    if (r.buffer) wgpuBufferRelease(r.buffer);
    r.size = std::max<std::uint64_t>((bytes + bytes / 4 + 0xFFFFu) & ~0xFFFFull, 0x10000u);
    r.buffer = make_buffer(r.size, usage);
    return true;
}

void tape_send(Tape &k, Lot &l) {
    const WGPUBufferUsage storage = WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst;
    const std::uint64_t shapes = l.shape_words * 4, side = l.shape_words / kPrimWords * 16;
    bool made = tape_room(l.data, l.arena.size() * 4 + shapes, storage);
    made |= tape_room(l.params, l.records.size() * kParamStride, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
    made |= tape_room(l.sent, shapes, storage);
    made |= tape_room(l.corners, side, storage);
    if (made || !l.group || l.edition != g_group_edition) {
        l.edition = g_group_edition;
        if (l.group) wgpuBindGroupRelease(l.group), wgpuBindGroupRelease(l.mix);
        if (l.card_group) wgpuBindGroupRelease(l.card_group);
        l.group = make_group(l.params.buffer, l.data.buffer);
        l.card_group = g_card_layout ? card_group_of(l.params.buffer, l.data.buffer) : nullptr;
        WGPUBindGroupEntry e[5];
        const WGPUBuffer buffers[5] = {g_tape_params, l.sent.buffer, l.corners.buffer, k.was.buffer, l.data.buffer};
        for (std::uint32_t i = 0; i < 5; ++i) e[i] = WGPU_BIND_GROUP_ENTRY_INIT, e[i].binding = i, e[i].buffer = buffers[i], e[i].size = i ? WGPU_WHOLE_SIZE : kTapeParams;
        WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        d.layout = g_tape_layout, d.entryCount = 5, d.entries = e;
        l.mix = wgpuDeviceCreateBindGroup(g_device, &d);
    }
    const auto write = [](WGPUBuffer to, const void *from, std::uint64_t bytes) {
        if (bytes) g_tape_writes.push_back({to, from, static_cast<std::size_t>(bytes)});
    };
    write(l.data.buffer, l.arena.data(), l.arena.size() * 4);
    write(l.params.buffer, l.records.data(), l.records.size() * kParamStride);
    write(l.sent.buffer, l.shapes.data(), shapes);
    write(l.corners.buffer, l.side.words.get(), side);
    l.on_card = true;
}

void tape_swap(Lot &l) {
    std::swap(l.commands, g_commands), std::swap(l.records, g_param_records), std::swap(l.cards, g_card_jobs), std::swap(l.fx, g_fx_jobs);
    std::swap(l.data.buffer, g_data), std::swap(l.params.buffer, g_params), std::swap(l.group, g_group), std::swap(l.card_group, g_card_group);
}

// Part of submit(), before its own commands. `commands` carries out g_commands in `pass` (which it may end and begin).
template <class Begin, class Commands>
void tape_encode(WGPUCommandEncoder enc, WGPUComputePassEncoder &pass, const Begin &begin, const Commands &commands) {
    const Play p = g_play;
    g_play = {};
    Tape &k = *p.tape;
    const auto end = [&] {
        if (pass) wgpuComputePassEncoderEnd(pass), wgpuComputePassEncoderRelease(pass), pass = nullptr;
    };
    const std::uint64_t picture = static_cast<std::uint64_t>(kTapePicture) * g_scale * g_scale;
    const bool begins = !p.first, ends = p.to == k.used;
    if (begins && !k.plays) {
        if (tape_room(k.was, static_cast<std::uint64_t>(k.count) * 16, WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst)) ++g_group_edition;
        g_tape_writes.push_back({k.was.buffer, k.from, static_cast<std::size_t>(k.count) * 16});
    }
    if (begins && k.palettes + 2 >= kClutSlots) {  // its last palettes lie where the first came from: that one is put back each time
        end();
        const std::uint64_t slot = static_cast<std::uint64_t>(k.palette) * kClutEntries * 4;
        if (k.plays) wgpuCommandEncoderCopyBufferToBuffer(enc, g_tape_palette, 0, g_clut, slot, kClutEntries * 4);
        else wgpuCommandEncoderCopyBufferToBuffer(enc, g_clut, slot, g_tape_palette, 0, kClutEntries * 4);
    }
    if (begins && k.looks_back) {  // (between.inl, work_off)
        end();
        const WGPUBuffer keep = memory_kept(k.plays ? 1 : 0, picture);
        wgpuCommandEncoderCopyBufferToBuffer(enc, g_vram, picture, keep, 0, picture);
        if (k.plays) wgpuCommandEncoderCopyBufferToBuffer(enc, memory_kept(0, picture), 0, g_vram, picture, picture);
    }
    for (std::size_t i = p.first; i < p.to; ++i) {
        Lot &l = *k.lots[i];
        const std::uint32_t shapes = static_cast<std::uint32_t>(l.shape_words / kPrimWords);
        const bool fresh = !l.on_card;
        if (fresh) tape_send(k, l);
        struct { float t; std::uint32_t shapes; std::int32_t scale; std::uint32_t at; std::int32_t side[2]; std::uint32_t own, unused; } way{
            p.t, shapes, static_cast<std::int32_t>(g_scale), static_cast<std::uint32_t>(l.arena.size()), {p.side[0], p.side[1]}, p.t >= 1.0f ? 1u : 0u, 0};
        static_assert(sizeof way == kTapeParams);
        const std::uint32_t offset = static_cast<std::uint32_t>(i % kTapeLots) * kParamStride;
        wt::write(g_queue, g_tape_params, offset, &way, sizeof way);
        if (shapes) {
            if (!pass) begin();
            wgpuComputePassEncoderSetPipeline(pass, g_tape_mix);
            wgpuComputePassEncoderSetBindGroup(pass, 0, l.mix, 1, &offset);
            const std::uint32_t groups = (shapes + 63) / 64;
            wgpuComputePassEncoderDispatchWorkgroups(pass, std::min(groups, 65535u), (groups + 65534) / 65535, 1);
        }
        const bool stale = g_card_group_stale;
        tape_swap(l);
        g_card_group_stale = false, g_card_into_stale = true;
        g_replay = !fresh, g_leave_walls = !p.last;
        commands();
        if (!g_card_copies.empty()) end(), card_copy(enc);
        g_replay = g_leave_walls = false;
        tape_swap(l);
        g_card_group_stale = stale, g_card_into_stale = true;
    }
    if (!ends) return;
    if (k.looks_back && k.plays) end(), wgpuCommandEncoderCopyBufferToBuffer(enc, memory_kept(1, picture), 0, g_vram, 0, picture);
    ++k.plays;
    k.submits = g_submits;
}

// The effects of a picture of the tape: their numbers for this moment.
void tape_effects(const Tape &k, FxJob &f, float t, const TapeCamera *cameras, std::size_t many) {
    if (f.people) f.people->pieces.wait();
    FxJob fresh;
    fresh.raw = f.raw;
    f = std::move(fresh);
    FxRaw &r = *f.raw;
    std::uint32_t words[E::kWords];
    std::memcpy(words, r.words, sizeof words);
    const bool own = t >= 1.0f;
    if (!own && r.camera < many && cameras[r.camera].good) {
        std::memcpy(words + E::kMatrix, cameras[r.camera].matrix, sizeof cameras[0].matrix);
        std::memcpy(words + E::kTarget, cameras[r.camera].target, sizeof cameras[0].target);
    }
    f.on = r.on;
    if (f.skip = !fx_numbers(f, r, words); f.skip) return;
    const PeopleWay way{k.corners, k.from, t, k.before};
    up_picture(f, r, &way);
}
