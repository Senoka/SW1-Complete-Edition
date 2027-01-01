// Batches drawn by the graphics card's own triangle hardware (part of gpu.cpp; the programs are card.wgsl, card_store.wgsl and card_unpack.wgsl).
// From our Dynasty Warriors 4 project.
//
// The painter (gs.wgsl, raster) sorts every shape into tiles on the processor and then goes through each tile's list for every sample, in a compute
// program. That is exact for anything the console can do, and it is most of the card's time, however few soldiers there are. Nearly all a game draws
// are plain triangles and sprites, though: a depth test, a texture, the usual blending. Those the card finds, tests and blends by itself. The picture
// and the depth under a batch are copied out of the console's memory into two textures, the shapes drawn over them in their order, and the textures
// copied back, so whatever comes before and after needs to know nothing of it.
//
// Texture, colour, fog, the alpha test and the edges of upright rectangles are the painter's own functions, taken from gs.wgsl as it is built in. What
// can differ is the last bit of a blended colour. Anything else (card_key) stays with the painter. PS2_CARD=0: all of it.

void submit(WGPUTextureView present_view);
WGPUBindGroup make_group(WGPUBuffer params, WGPUBuffer data, WGPUBuffer last);
constexpr std::uint32_t kByChance = 0x2000u;  // word 1 of a shape: a triangle that only looks like half of a rectangle


struct CardRun {
    std::uint32_t first, count;  // shapes
    std::uint32_t key;           // CardKey
};
struct CardJob {
    std::uint32_t param = 0, width = 0, height = 0;    // the target, in samples
    std::uint32_t x = 0, y = 0, w = 0, h = 0;          // the batch's box in it
    std::uint32_t fbp = 0, fbw = 0, fpsm = 0, zbp = 0, zpsm = 0;
    bool zwrite = false, depth = false;                // it writes the depth, looks at it or writes it
    bool marks = false, first_marks = false, last_marks = false;  // the effects want to know the depth of what is drawn
    bool load = true, store = true;                    // the picture comes from the console's memory before it, goes back after it (card_plan)
    std::uint32_t frame = 0, back = 0;                 // the parameters the first and the last of these go by
    std::uint32_t lx = 0, ly = 0, lw = 0, lh = 0;      // what of it comes
    std::vector<CardRun> runs;
};
// A pipeline: depth test (2 bits), depth written, minus, alpha kept, pixels without depth afterwards, mipmaps, the card's own textures, colour kept, a glow by the
// alpha that is there (Cs * Ad + Cd, drawn twice with half of it: that alpha goes up to twice the whole)
enum CardKey : std::uint32_t { kCardZTest = 3, kCardZWrite = 4, kCardMinus = 8, kCardKeepAlpha = 16, kCardSoft = 32, kCardMip = 64, kCardQuick = 128, kCardKeepColor = 256, kCardByAlpha = 512, kCardKeys = 1024, kCardNever = 1024, kCardFail = 3u << 11 };
constexpr std::uint32_t kCardFlat = 1u << 13;  // of a run: quick sprites, six corners each, counted from kFlatCorners on (no program of its own: vs_quick, flat_corner)
constexpr std::uint32_t kFlatCorners = 0x40000000u;
constexpr std::uint32_t kCardNo = ~0u;

bool g_card_on = false, g_card_group_stale = true, g_card_into_stale = true;  // (rebuild_group: a buffer is another one)
std::vector<CardJob> g_card_jobs;  // of the submit being built
WGPUBindGroupLayout g_card_layout = nullptr, g_card_store_layout = nullptr;
WGPUPipelineLayout g_card_pipeline_layout = nullptr;
WGPUBindGroupLayout g_card_textures_layout = nullptr;
WGPUComputePipeline g_card_unpack = nullptr;
WGPUBindGroup g_card_textures_group = nullptr;
WGPUBindGroup g_card_group = nullptr, g_card_store_group = nullptr;
WGPUShaderModule g_card_module = nullptr;
WGPURenderPipeline g_card_load = nullptr;
WGPUComputePipeline g_card_store = nullptr;
std::atomic<WGPURenderPipeline> g_card_pipelines[kCardKeys] = {};
std::atomic<bool> g_card_done{false};   // every program that is made beforehand is there (or cannot be made)
std::atomic<bool> g_card_ready{false};
WGPURenderPipeline g_card_mark[3] = {};  // quick; others; those with mipmaps
WGPUComputePipeline g_card_store_marks = nullptr;
WGPUBindGroupLayout g_card_marks_layout = nullptr;
WGPUBindGroup g_card_marks_group = nullptr;
WGPUTexture g_card_marks = nullptr;
WGPUTextureView g_card_marks_view = nullptr;
std::uint32_t g_card_marks_width = 0, g_card_marks_height = 0;
WGPUTexture g_card_color = nullptr, g_card_depth = nullptr;
WGPUTextureView g_card_color_view = nullptr, g_card_depth_view = nullptr;
std::uint32_t g_card_width = 0, g_card_height = 0;
bool g_card_fma = false;
std::uint64_t g_card_batches = 0, g_card_shapes = 0;
const char *g_card_why = "";  // what kept the last batch from the card (PS2_CARD_STAT)

// ---- The game's textures
// The painter unpacks every texel where it is read: its place in the console's scrambled memory, the palette, four of them for a smooth one, for every pixel. Half the time of a picture went there.
// Here a texture is unpacked once, into a layer of one of five of the card's own (by its longer side), and stays until its bytes or its palette are others: the names the decode cache gives to
// them (texture_id, palette_id) say so. Pictures the game drew itself, textures with levels and those that repeat a part of themselves are read as before.
constexpr std::uint32_t kCardClasses = 5;
constexpr std::uint32_t kCardLayers[kCardClasses] = {256, 256, 160, 64, 16};  // at most: 5, 21, 53, 85 and 85 MB
constexpr std::uint32_t kCardFirst[kCardClasses] = {64, 64, 32, 8, 2};         // at first: 39 MB together. Twice as many when one that had to go is wanted again soon (card_grow)
std::uint32_t g_card_made[kCardClasses] = {};  // so many layers the card has; g_card_kept may be ahead of it until the next submit
// Tests: PS2_GPU_ROOM=s one layer at first, and room given back after half a second; =x the same, and what was there is lost on the way (pictures must come out wrong)
const bool g_card_tiny = full_from_the_start('s') || full_from_the_start('x'), g_card_lose = full_from_the_start('x');
std::uint32_t card_first(std::uint32_t kind) { return g_card_tiny ? 1u : kCardFirst[kind]; }
struct CardTexture {
    std::uint64_t name = 0, used = 0;
};
std::vector<CardTexture> g_card_kept[kCardClasses];
std::unordered_map<std::uint64_t, std::uint32_t> g_card_index;  // name: layer | class << 10
constexpr std::uint32_t kCardLevels = 7;
WGPUTexture g_card_textures[kCardClasses] = {};
// They are unpacked into this buffer and copied from there, each into its layer. (Written into the layers by the program itself, every one of them had wgpu look after all layers and levels
// of its kind again, and keep the lists.)
constexpr std::uint32_t kCardSheetWords = 8u << 20;  // at most
constexpr std::uint32_t kCardSheetFirst = 2u << 20;
std::uint32_t g_card_sheet_words = kCardSheetFirst, g_card_sheet_made = 0;  // wanted now, and what the buffer has
std::uint32_t g_card_sheet_most[2] = {};  // the most a submit needed, in this stretch and in the one before
WGPUBuffer g_card_sheet = nullptr;
WGPUBindGroup g_card_into = nullptr;  // the painter's buffers with that one in the place of exact_depths
std::uint32_t g_card_sheet_used = 0;
std::uint64_t g_card_sheet_serial = ~0ull;  // the submit g_card_sheet_used is of
std::vector<std::uint32_t> g_card_copies;    // the parameters of those unpacked and not copied yet
std::uint64_t g_card_unpacked = 0;

std::map<std::string, std::uint64_t> g_card_no_texture;  // PS2_CARD_STAT: why textures were not unpacked
std::uint32_t card_no_texture(const char *why) {
    static const bool stat = !os::env("PS2_CARD_STAT").empty();
    if (stat) ++g_card_no_texture[why];
    return kCardNo;
}
bool sheet_has(std::uint32_t words) {  // room for so many more in this submit
    const std::uint32_t need = g_card_sheet_used + words;
    while (need > g_card_sheet_words && g_card_sheet_words < kCardSheetWords) g_card_sheet_words *= 2;
    g_card_sheet_most[0] = std::max(g_card_sheet_most[0], std::min(need, kCardSheetWords));
    return need <= g_card_sheet_words;
}
// The word a corner gets for this set-up's texture (vs_quick), or kCardNo; a texture that is not there yet is unpacked by a command before the batch
// (reach: the lowest row of the texture its shapes read, asked for only when something is drawn further down in it)
template <typename Reach> std::uint32_t card_texture(const std::uint32_t *w, std::uint32_t setup_at, const std::uint32_t *mip, std::uint32_t mip_at, Reach &&reach) {
    if (!(w[0] & 2u)) return 0;
    const std::uint32_t tw = w[15] & 0xFFu, th = w[15] >> 8, bigger = std::max(tw, th);
    if (bigger > 10) return card_no_texture("too large");
    // (a part of it that repeats: quick_part puts its texels together, when all of the part lies in the texture)
    const bool part = ((w[7] >> 24) & 3u) == 3u || ((w[7] >> 26) & 3u) == 3u;
    static const bool parts = os::env("PS2_CARD_PARTS") != "0";
    if (part) {
        const auto beside = [&](std::uint32_t shift, std::uint32_t region, std::uint32_t size) { return ((w[7] >> shift) & 3u) == 3u && ((region & 0xFFFFu) | (region >> 16)) >> size; };
        if (!parts || (mip && mip[0]) || beside(24, w[18], tw) || beside(26, w[19], th)) return card_no_texture("repeats a part of itself");
    }
    std::uint64_t ident;
    std::uint32_t rows = 0;  // so many are there, 0: all
    static const bool tops = os::env("PS2_CARD_TOPS") != "0";
    if (!texture_id(w, ident)) {
        if (!tops || part || (mip && mip[0]) || !((w[7] >> 26) & 3u) || !(rows = texture_top(w, ident)) || reach() >= rows) return card_no_texture("no name for its bytes");
    }
    if (g_scale > 1 && rendered(pages(w[12], w[13], w[14], 0, 0, (1 << tw) - 1, (rows ? static_cast<int>(rows) : 1 << th) - 1))) return card_no_texture("drawn by the game");
    std::uint32_t key[8];
    key_of(w, key);
    std::uint64_t name = kept_hash(key, palette_id(w), ident);
    const std::uint32_t top = mip && mip[0] ? mip_top_of(mip) : 0;
    for (std::uint32_t n = 1; n <= top; ++n) {  // each level lies somewhere else, and any of them may have changed
        std::uint32_t level[kSetupWords];
        std::memcpy(level, w, sizeof level);
        const std::uint32_t lw = tw > n ? tw - n : 0u, lh = th > n ? th - n : 0u;
        level[12] = mip[n] & 0x3FFFu, level[13] = (mip[n] >> 14) & 0x3Fu, level[15] = lw | lh << 8;
        fmt_words(level[14], level[12], level[13], level + 25);
        if (!texture_id(level, ident) || (g_scale > 1 && rendered(pages(level[12], level[13], level[14], 0, 0, (1 << lw) - 1, (1 << lh) - 1)))) return card_no_texture("a level without a name or drawn by the game");
        name = mix64(mix64(name, ident), level[15]);
    }
    name |= 1;
    const std::uint32_t kind = bigger > 6 ? bigger - 6 : 0, rest = tw << 16 | th << 20;
    std::vector<CardTexture> &kept = g_card_kept[kind];
    if (const auto it = g_card_index.find(name); it != g_card_index.end()) {
        kept[it->second & 1023u].used = g_serial;
        return it->second | rest;
    }
    static const bool all = full_from_the_start('t');
    if (kept.empty()) kept.resize(all ? kCardLayers[kind] : card_first(kind));
    std::uint32_t layer = 0;
    for (std::uint32_t i = 1; i < kept.size() && kept[layer].name; ++i)
        if (!kept[i].name || kept[i].used < kept[layer].used) layer = i;
    const bool back = g_gone_textures.back(name);
    if (kept[layer].name && kept.size() < kCardLayers[kind] && (back || in_use(kept[layer].used))) {
        layer = static_cast<std::uint32_t>(kept.size());
        kept.resize(std::min<std::size_t>(kept.size() * 2, kCardLayers[kind]));
    }
    if (kept[layer].name && in_use(kept[layer].used)) return card_no_texture("no layer free");  // all of them are wanted by this very submit
    const std::uint32_t levels = top + 1;
    std::uint32_t words = 0;
    for (std::uint32_t n = 0; n < levels; ++n) words += std::max(64u, 64u << kind >> n) * (64u << kind >> n);
    if (g_card_sheet_serial != g_serial + g_lots) g_card_sheet_serial = g_serial + g_lots, g_card_sheet_used = 0;  // (tape.inl: several lots with one g_serial)
    if (!sheet_has(words)) return card_no_texture("the sheet is full");
    if (kept[layer].name) g_card_index.erase(kept[layer].name), g_gone_textures.note(kept[layer].name);
    kept[layer] = {name, g_serial};
    g_card_index.emplace(name, layer | kind << 10);
    ++g_card_unpacked;
    for (std::uint32_t n = 0; n < levels; ++n) {
        const std::uint32_t size = 64u << kind >> n, row = std::max(64u, size);  // (a row of a copy has 256 bytes at least)
        const std::uint32_t groups = std::max(1u, (8u << kind) >> n);
        g_commands.push_back({kUnpack, groups, groups, push_params({0, 0, setup_at, g_card_sheet_used, row, n, mip_at, 0, n, size, layer, kind, 0, 0, rows})});
        g_card_sheet_used += row * size;
    }
    PageMask reads = page_mask(w[12], w[13], w[14], 0, 0, (1 << tw) - 1, (rows ? static_cast<int>(rows) : 1 << th) - 1);  // (late.inl)
    for (std::uint32_t n = 1; n <= top; ++n) add_pages(reads, mip[n] & 0x3FFFu, (mip[n] >> 14) & 0x3Fu, w[14], 0, 0, (1 << (tw > n ? tw - n : 0u)) - 1, (1 << (th > n ? th - n : 0u)) - 1);
    g_reads.push_back(reads);
    for (std::size_t k = g_commands.size() - levels; k < g_commands.size(); ++k) g_commands[k].reads = static_cast<std::uint32_t>(g_reads.size());
    return layer | kind << 10 | rest;
}

void card_unpack(WGPUComputePassEncoder pass, const Command &c) {
    const std::uint32_t offset = c.param * kParamStride;
    wgpuComputePassEncoderSetPipeline(pass, g_card_unpack);
    if (g_card_into_stale) {
        if (g_card_into) wgpuBindGroupRelease(g_card_into);
        g_card_into = make_group(g_params, g_data, g_card_sheet);
        g_card_into_stale = false;
    }
    wgpuComputePassEncoderSetBindGroup(pass, 0, g_card_into, 1, &offset);
    wgpuComputePassEncoderDispatchWorkgroups(pass, c.x, c.y, 1);
    g_card_copies.push_back(c.param);
}

// What was unpacked goes to its place, before the next batch (no pass is open)
void card_copy(WGPUCommandEncoder enc) {
    for (const std::uint32_t param : g_card_copies) {
        const auto &p = g_param_records[param];
        WGPUTexelCopyBufferInfo from = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
        from.buffer = g_card_sheet, from.layout.offset = static_cast<std::uint64_t>(p[3]) * 4, from.layout.bytesPerRow = p[4] * 4, from.layout.rowsPerImage = p[9];
        WGPUTexelCopyTextureInfo to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        to.texture = g_card_textures[p[11]], to.mipLevel = p[8], to.origin = {0, 0, p[10]};
        const WGPUExtent3D size = {p[9], p[9], 1};
        wgpuCommandEncoderCopyBufferToTexture(enc, &from, &to, &size);
    }
    g_card_copies.clear();
}

WGPUBuffer make_buffer(std::uint64_t size, WGPUBufferUsage usage);

WGPUTextureView g_card_views[kCardClasses] = {};
void card_rooms_told() {
    std::fprintf(stderr, "[room] picture %llu: layers %u %u %u %u %u, %u MB to unpack\n", static_cast<unsigned long long>(frame_count()), g_card_made[0], g_card_made[1], g_card_made[2],
                 g_card_made[3], g_card_made[4], g_card_sheet_made >> 18);
}
// Another texture for this class, with so many layers. Gives the one before.
WGPUTexture card_layers(std::uint32_t i, std::uint32_t layers) {
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.usage = WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc | WGPUTextureUsage_TextureBinding;
    td.size = {64u << i, 64u << i, layers};
    td.format = WGPUTextureFormat_RGBA8Unorm;
    td.mipLevelCount = kCardLevels;
    const WGPUTexture old = g_card_textures[i];
    g_card_textures[i] = wgpuDeviceCreateTexture(g_device, &td);
    WGPUTextureViewDescriptor vd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    vd.dimension = WGPUTextureViewDimension_2DArray;
    if (g_card_views[i]) wgpuTextureViewRelease(g_card_views[i]);
    g_card_views[i] = wgpuTextureCreateView(g_card_textures[i], &vd);
    return old;
}
void card_move(WGPUCommandEncoder enc, WGPUTexture old, std::uint32_t i, std::uint32_t from, std::uint32_t to, std::uint32_t layers) {
    for (std::uint32_t n = 0; n < kCardLevels && !g_card_lose; ++n) {
        WGPUTexelCopyTextureInfo a = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT, b = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        a.texture = old, b.texture = g_card_textures[i], a.mipLevel = b.mipLevel = n, a.origin = {0, 0, from}, b.origin = {0, 0, to};
        const WGPUExtent3D size = {64u << i >> n, 64u << i >> n, layers};
        wgpuCommandEncoderCopyTextureToTexture(enc, &a, &b, &size);
    }
}
void card_send(WGPUCommandEncoder enc) {
    if (!enc) return;
    post::drain();
    const WGPUCommandBuffer done = wgpuCommandEncoderFinish(enc, nullptr);
    wgpuQueueSubmit(g_queue, 1, &done);
    wgpuCommandBufferRelease(done), wgpuCommandEncoderRelease(enc);
}
void card_bind_textures() {
    static WGPUSampler sampler = nullptr;
    WGPUBindGroupEntry e[6];
    for (auto &x : e) x = WGPU_BIND_GROUP_ENTRY_INIT;
    for (std::uint32_t i = 0; i < kCardClasses; ++i) e[1 + i].binding = 1 + i, e[1 + i].textureView = g_card_views[i];
    if (!sampler) {
        WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
        sd.addressModeU = sd.addressModeV = WGPUAddressMode_Repeat;
        sd.magFilter = sd.minFilter = WGPUFilterMode_Linear;
        sd.mipmapFilter = WGPUMipmapFilterMode_Linear;
        sampler = wgpuDeviceCreateSampler(g_device, &sd);
    }
    e[0].binding = 0, e[0].sampler = sampler;
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = g_card_textures_layout, d.entryCount = 6, d.entries = e;
    if (g_card_textures_group) wgpuBindGroupRelease(g_card_textures_group);
    g_card_textures_group = wgpuDeviceCreateBindGroup(g_device, &d);
}

// Before a submit is worked out, and once at the start: what the textures need more than they have. Larger ones, with what the old ones hold; layers keep their numbers, so a tape's
// commands (tape.inl) stay right. The sheet holds nothing from one submit to the next.
void card_grow() {
    if (!g_card_textures_layout) return;
    static const bool all = full_from_the_start('t');
    static std::uint64_t since = 0;
    if (all) g_card_sheet_words = kCardSheetWords;
    else if (g_serial > since + 2000) {  // A battle that begins unpacks nearly everything at once, then hardly anything: half the room goes back when a quarter was enough for two such stretches
        const std::uint32_t most = std::max(g_card_sheet_most[0], g_card_sheet_most[1]);
        if (g_card_sheet_made > kCardSheetFirst && g_card_sheet_words == g_card_sheet_made && most <= g_card_sheet_made / 4) g_card_sheet_words = g_card_sheet_made / 2;
        g_card_sheet_most[1] = g_card_sheet_most[0], g_card_sheet_most[0] = 0, since = g_serial;
    }
    const bool sheet = g_card_sheet_words != g_card_sheet_made;
    if (sheet) {
        if (g_card_sheet) wgpuBufferRelease(g_card_sheet);
        g_card_sheet = make_buffer(static_cast<std::uint64_t>(g_card_sheet_words) * 4, WGPUBufferUsage_Storage | WGPUBufferUsage_CopySrc);
        g_card_sheet_made = g_card_sheet_words;
        g_card_into_stale = true;
    }
    WGPUCommandEncoder enc = nullptr;
    bool textures = false;
    for (std::uint32_t i = 0; i < kCardClasses; ++i) {
        const std::uint32_t wanted = std::max<std::uint32_t>({all ? kCardLayers[i] : 1u, g_card_made[i], static_cast<std::uint32_t>(g_card_kept[i].size())});
        if (wanted <= g_card_made[i]) continue;
        textures = true;
        const WGPUTexture old = card_layers(i, wanted);
        if (old) {
            if (!enc) enc = wgpuDeviceCreateCommandEncoder(g_device, nullptr);
            card_move(enc, old, i, 0, 0, g_card_made[i]);
            wgpuTextureRelease(old);
        }
        g_card_made[i] = wanted;
    }
    card_send(enc);
    if (g_room_log && (sheet || textures)) card_rooms_told();
    if (textures) card_bind_textures();
}

// After a submit, when no command waits any more and no tape either: a menu may have needed hundreds of layers that a battle never fills. What was drawn with in the last ten seconds
// moves together, into as few as are enough for it and some more.
void card_shrink() {
    static std::uint64_t since = 0, serial = 0;
    if (frame_count() < since + (g_card_tiny ? 30 : 600) && frame_count() >= since) return;
    static const bool all = full_from_the_start('t');
    if (g_hold != ~0ull || g_bench.capturing || !g_card_textures_layout || all) return;
    WGPUCommandEncoder enc = nullptr;
    for (std::uint32_t i = 0; i < kCardClasses && serial; ++i) {
        std::vector<CardTexture> &kept = g_card_kept[i];
        if (g_card_made[i] <= card_first(i) || kept.size() != g_card_made[i]) continue;
        const auto wanted = [&](const CardTexture &k) { return k.name && k.used >= serial; };
        const auto n = static_cast<std::uint32_t>(std::count_if(kept.begin(), kept.end(), wanted));
        const std::uint32_t layers = std::max(card_first(i), std::bit_ceil(n + n / 4));
        if (layers > g_card_made[i] / 2) continue;
        const WGPUTexture old = card_layers(i, layers);
        if (!enc) enc = wgpuDeviceCreateCommandEncoder(g_device, nullptr);
        std::vector<CardTexture> now(layers);
        std::uint32_t to = 0;
        for (std::uint32_t from = 0; from < kept.size(); ++from) {
            if (!kept[from].name) continue;
            if (!wanted(kept[from])) {
                g_card_index.erase(kept[from].name);
                continue;
            }
            card_move(enc, old, i, from, to, 1);
            g_card_index[kept[from].name] = to | i << 10;
            now[to++] = kept[from];
        }
        kept = std::move(now), g_card_made[i] = layers;
        wgpuTextureRelease(old);
    }
    since = frame_count(), serial = g_serial;
    if (!enc) return;
    card_send(enc);
    card_bind_textures();
    if (g_room_log) card_rooms_told();
}

// The functions of gs.wgsl a pixel needs, one top-level piece after the other: no compute programs, nothing that writes. early() is another one here, and plot() ends after the alpha test.
std::string card_source() {
    const std::string all = kGsShader;
    std::string out = "enable dual_source_blending;\n", piece;
    int depth = 0;
    for (std::size_t at = 0; at < all.size();) {
        const std::size_t end = std::min(all.find('\n', at), all.size() - 1);
        const std::string line = all.substr(at, end + 1 - at);
        at = end + 1;
        if (piece.empty() && (line.size() < 2 || line.starts_with("//"))) continue;
        piece += line;
        const std::string code = line.substr(0, line.find("//"));
        for (const char c : code) depth += c == '{' ? 1 : c == '}' ? -1 : 0;
        const std::size_t last = code.find_last_not_of(" \n\r\t");
        if (depth || last == std::string::npos || (code[last] != ';' && code[last] != '}')) continue;
        const auto has = [&](const char *what) { return piece.find(what) != std::string::npos; };
        const auto swap = [&](const char *from, const char *to) {
            for (std::size_t p; (p = piece.find(from)) != std::string::npos;) piece.replace(p, std::strlen(from), to);
        };
        if (has("@compute") || has("var<workgroup>") || has("fn store") || has("fn write_") || has("fn early(") || has("fn depth_at(") || has("override ROWS") || has("override TILE") || has("> exact_depths:")) {
            piece.clear();
            continue;
        }
        swap("var<storage, read_write>", "var<storage, read>");
        swap("array<atomic<u32>>", "array<u32>");
        swap("atomicLoad(&", "(");
        if (has("fn plot(")) {
            const std::size_t cut = piece.find("        if (!ok) {");
            if (cut == std::string::npos) return {};
            piece.resize(cut);
            piece += "        let fail = mode(s, 4u, 2u);\n        let bare = !ok && fail != 0u;  // it gives something all the same\n"
                     "        if ((!ok && !bare) || (bare && (!has(s, F_ZMSK) || fail != 1u || mode(s, 0u, 3u) == 0u)) != (SOFT != 0u)) {\n            return;\n        }\n"
                     "    } else if (SOFT != 0u) {\n        return;\n    }\n"
                     "    card_c = vec4<i32>(r, g, b, a);\n    card_z = z;\n    card_q = at.q;\n    card_hit = true;\n}\n";
            // once more with the card's own textures
            std::string quick = piece;
            const std::size_t from = quick.find("        // One level (two when"), to = quick.find("        let tr = i32(t & 0xFFu);");
            if (from == std::string::npos || to == std::string::npos) return {};
            quick.replace(from, to - from, "        let t = quick_texel(s, u, v, q);\n");
            quick.replace(quick.find("fn plot("), 8, "fn plot_quick(");
            out += quick;
        }
        out += piece;
        piece.clear();
    }
    return out + kCardShader;
}

std::size_t card_constants(WGPUConstantEntry *constants, std::uint32_t key, bool load) {
    std::size_t n = 0;
    const auto set = [&](const char *name, double value) { constants[n] = WGPU_CONSTANT_ENTRY_INIT, constants[n].key = view(name), constants[n++].value = value; };
    set("SCALE", static_cast<double>(g_scale));
    if (load) return n;
    set("EXPLICIT_FMA", g_card_fma ? 1.0 : 0.0);
    set("SHARP", static_cast<double>(g_sharp_2d));
    set("EDGE_CLAMP", g_scale_edges ? 1.0 : 0.0);
    set("HAS_MIP", key & kCardMip ? 1.0 : 0.0);
    set("SOFT", key & kCardSoft ? 1.0 : 0.0);
    return n;
}

std::mutex &g_card_mutex = *new std::mutex;
std::condition_variable &g_card_wake = *new std::condition_variable;
std::vector<std::uint32_t> &g_card_wanted = *new std::vector<std::uint32_t>;
std::uint32_t g_card_asked[kCardKeys] = {};
std::uint32_t g_card_edition = 0;  // counts the resolutions there have been: the programs are made for one (under g_card_mutex)

WGPURenderPipeline card_make(std::uint32_t key, bool load, bool marks = false);

// Whether the pipeline is there; if not, it is asked for
bool card_has(std::uint32_t key) {
    if (g_card_pipelines[key].load(std::memory_order_acquire)) return true;
    static const bool wait = os::env("PS2_CARD_WAIT") == "1";
    if (wait) {  // (for comparisons)
        g_card_pipelines[key].store(card_make(key, false), std::memory_order_release);
        return true;
    }
    if (!g_card_asked[key]) {
        g_card_asked[key] = 1;
        if (!os::env("PS2_CARD_STAT").empty()) std::fprintf(stderr, "[card] asked for %u\n", key);
        const std::lock_guard lock(g_card_mutex);
        g_card_wanted.push_back(key);
        g_card_wake.notify_one();
    }
    return false;
}

// The pipelines a shape with this key is drawn with: one, or two when what fails the alpha test gives something as well
int card_passes(std::uint32_t key, std::uint32_t *pass) {
    const std::uint32_t plain = key & (kCardKeys - 1), fail = (key & kCardFail) >> 11;
    int n = 0;
    if (key & kCardByAlpha) {
        pass[n++] = plain | kCardKeepAlpha, pass[n++] = plain;
        return n;
    }
    pass[n++] = key & kCardNever ? plain | kCardSoft : plain & ~static_cast<std::uint32_t>(kCardSoft);
    if (key & kCardSoft) {
        if (fail == 2) {
            if (plain & kCardZWrite) pass[n++] = (plain & ~static_cast<std::uint32_t>(kCardMinus)) | kCardKeepAlpha | kCardKeepColor;  // depth only
        } else pass[n++] = (plain & ~static_cast<std::uint32_t>(kCardZWrite)) | (fail == 3 ? kCardKeepAlpha : 0);
    }
    return n;
}

bool card_likely() { return g_card_on && g_card_ready.load(std::memory_order_acquire); }

WGPURenderPipeline card_make(std::uint32_t key, bool load, bool marks) {
    WGPUConstantEntry constants[8], scale = WGPU_CONSTANT_ENTRY_INIT;
    scale.key = view("SCALE"), scale.value = static_cast<double>(g_scale);
    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = key & kCardMinus ? WGPUBlendOperation_ReverseSubtract : WGPUBlendOperation_Add;
    blend.color.srcFactor = key & kCardByAlpha ? WGPUBlendFactor_DstAlpha : WGPUBlendFactor_One, blend.color.dstFactor = WGPUBlendFactor_Src1;
    blend.alpha.operation = WGPUBlendOperation_Add, blend.alpha.srcFactor = WGPUBlendFactor_One, blend.alpha.dstFactor = WGPUBlendFactor_Zero;
    WGPUColorTargetState color = WGPU_COLOR_TARGET_STATE_INIT;
    color.format = WGPUTextureFormat_RGBA8Unorm;
    if (!load && !marks) color.blend = &blend;
    if (marks) color.format = WGPUTextureFormat_R32Uint;
    if (key & kCardKeepAlpha) color.writeMask &= ~WGPUColorWriteMask_Alpha;
    if (key & kCardKeepColor) color.writeMask &= WGPUColorWriteMask_Alpha;
    WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
    depth.format = WGPUTextureFormat_Depth32Float;
    const std::uint32_t test = key & kCardZTest;
    depth.depthWriteEnabled = load || (key & kCardZWrite && !marks) ? WGPUOptionalBool_True : WGPUOptionalBool_False;
    depth.depthCompare = load || test == 1 ? WGPUCompareFunction_Always : test == 2 ? WGPUCompareFunction_GreaterEqual : WGPUCompareFunction_Greater;
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = g_card_module;
    fragment.entryPoint = view(load ? "fs_card_load" : key & kCardQuick ? (marks ? "fs_quick_marks" : "fs_quick") : marks ? "fs_card_marks" : "fs_card");
    fragment.constantCount = card_constants(constants, key, load), fragment.constants = constants;
    fragment.targetCount = 1, fragment.targets = &color;
    WGPURenderPipelineDescriptor rd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    rd.layout = g_card_pipeline_layout;
    rd.vertex.module = g_card_module;
    rd.vertex.entryPoint = view(load ? "vs_card_load" : key & kCardQuick ? "vs_quick" : "vs_card");
    if (!load) rd.vertex.constantCount = 1, rd.vertex.constants = &scale;
    rd.depthStencil = &depth;
    rd.fragment = &fragment;
    return wgpuDeviceCreateRenderPipeline(g_device, &rd);
}

// In a thread beside the start of the game: until the programs are there the painter draws
void card_begin(bool fma, bool trusted) {
    if (os::env("PS2_CARD") == "0" || hw::enabled() || !wgpuDeviceHasFeature(g_device, WGPUFeatureName_DualSourceBlending)) return;
    g_card_fma = fma;
    if (g_card_layout) {  // another resolution: all programs once more, by the thread there is; until then the painter draws
        g_card_ready.store(false, std::memory_order_release);
        for (auto &p : g_card_pipelines) p.store(nullptr, std::memory_order_release);
        std::fill(std::begin(g_card_asked), std::end(g_card_asked), 0u);
        const std::lock_guard lock(g_card_mutex);
        g_card_wanted.clear();
        ++g_card_edition;
        g_card_wake.notify_one();
        return;
    }
    WGPUBindGroupLayoutEntry e[8] = {};
    for (int i = 0; i < 8; ++i) {
        e[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        e[i].binding = static_cast<std::uint32_t>(i);
        e[i].visibility = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
        e[i].buffer.type = i == 2 ? WGPUBufferBindingType_Uniform : WGPUBufferBindingType_ReadOnlyStorage;
        e[i].buffer.hasDynamicOffset = i == 2;
        e[i].buffer.minBindingSize = i == 2 ? kParamStride : 0;
    }
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = 8, ld.entries = e;
    g_card_layout = wgpuDeviceCreateBindGroupLayout(g_device, &ld);
    WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    WGPUBindGroupLayoutEntry own[6];
    for (std::uint32_t i = 0; i < 6; ++i) {
        own[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        own[i].binding = i, own[i].visibility = WGPUShaderStage_Fragment;
        if (i) own[i].texture.sampleType = WGPUTextureSampleType_Float, own[i].texture.viewDimension = WGPUTextureViewDimension_2DArray;
        else own[i].sampler.type = WGPUSamplerBindingType_Filtering;
    }
    ld.entryCount = 6, ld.entries = own;
    g_card_textures_layout = wgpuDeviceCreateBindGroupLayout(g_device, &ld);
    const WGPUBindGroupLayout both[2] = {g_card_layout, g_card_textures_layout};
    pld.bindGroupLayoutCount = 2, pld.bindGroupLayouts = both;
    g_card_pipeline_layout = wgpuDeviceCreatePipelineLayout(g_device, &pld);
    card_grow();
    WGPUBindGroupLayoutEntry t[2] = {WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT, WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT};
    for (std::uint32_t i = 0; i < 2; ++i) {
        t[i].binding = i, t[i].visibility = WGPUShaderStage_Compute;
        t[i].texture.sampleType = i ? WGPUTextureSampleType_Depth : WGPUTextureSampleType_UnfilterableFloat;
        t[i].texture.viewDimension = WGPUTextureViewDimension_2D;
    }
    ld.entryCount = 2, ld.entries = t;
    g_card_store_layout = wgpuDeviceCreateBindGroupLayout(g_device, &ld);
    new std::thread([trusted] {  // never joined or destroyed: the program may end while it works
      struct Done { ~Done() { g_card_done.store(true, std::memory_order_release); } } done;
      std::uint32_t edition;
      {
          const std::lock_guard lock(g_card_mutex);
          edition = g_card_edition;
      }
      for (;;) {
        const auto start = std::chrono::steady_clock::now();
        const auto module_of = [trusted](const std::string &text) {
            WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
            source.code = WGPUStringView{text.data(), text.size()};
            WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
            md.nextInChain = &source.chain;
            return trusted ? wgpuDeviceCreateShaderModuleTrusted(g_device, &md, WGPUShaderRuntimeChecks_None) : wgpuDeviceCreateShaderModule(g_device, &md);
        };
        std::string text = card_source();
        const std::string store = std::string(kGsShader) + kCardStoreShader;
        if (const std::string path = os::env("PS2_CARD_SOURCE"); !path.empty())
            if (std::FILE *f = os::open(path.c_str(), "wb")) std::fwrite(text.data(), 1, text.size(), f), std::fclose(f);
        g_card_module = module_of(text);
        WGPUShaderModule store_module = module_of(store);
        if (!g_card_module || !store_module) return;
        g_card_load = card_make(0, true);
        const WGPUBindGroupLayout groups[2] = {g_layout, g_card_store_layout};
        WGPUPipelineLayoutDescriptor sl = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
        sl.bindGroupLayoutCount = 2, sl.bindGroupLayouts = groups;
        WGPUComputePipelineDescriptor cd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        WGPUConstantEntry scale = WGPU_CONSTANT_ENTRY_INIT;
        scale.key = view("SCALE"), scale.value = static_cast<double>(g_scale);
        cd.layout = wgpuDeviceCreatePipelineLayout(g_device, &sl);
        cd.compute.module = store_module, cd.compute.entryPoint = view("card_store"), cd.compute.constantCount = 1, cd.compute.constants = &scale;
        g_card_store = wgpuDeviceCreateComputePipeline(g_device, &cd);
        const std::string unpack = std::string(kGsShader) + kCardUnpackShader;
        WGPUShaderModule unpack_module = module_of(unpack);
        cd.layout = g_pipeline_layout;
        cd.compute.module = unpack_module, cd.compute.entryPoint = view("card_unpack");
        if (unpack_module) g_card_unpack = wgpuDeviceCreateComputePipeline(g_device, &cd);
        if (!g_card_load || !g_card_store || !g_card_unpack) return;
        // the depths the effects want
        WGPUBindGroupLayoutEntry m = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        m.binding = 2, m.visibility = WGPUShaderStage_Compute;
        m.texture.sampleType = WGPUTextureSampleType_Uint, m.texture.viewDimension = WGPUTextureViewDimension_2D;
        WGPUBindGroupLayoutDescriptor ml = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        ml.entryCount = 1, ml.entries = &m;
        g_card_marks_layout = wgpuDeviceCreateBindGroupLayout(g_device, &ml);
        const WGPUBindGroupLayout mark_groups[2] = {g_layout, g_card_marks_layout};
        sl.bindGroupLayouts = mark_groups;
        cd.layout = wgpuDeviceCreatePipelineLayout(g_device, &sl);
        cd.compute.module = store_module, cd.compute.entryPoint = view("card_store_marks");
        g_card_store_marks = wgpuDeviceCreateComputePipeline(g_device, &cd);
        int made = 0;
        for (const std::uint32_t k : {static_cast<std::uint32_t>(kCardQuick), 0u, static_cast<std::uint32_t>(kCardMip)}) g_card_mark[made++] = card_make(k | 2u, false, true);
        if (!g_card_store_marks || !g_card_mark[0] || !g_card_mark[1] || !g_card_mark[2]) return;
        // Those that nearly every picture wants, then those that some scenes asked for (PS2_CARD_STAT=1 tells). One that is not among them is made when a
        // batch first asks for it (card_has), and the painter draws that batch until it is there
        static constexpr std::uint16_t kCommon[] = {134, 6, 1, 133, 129, 162, 34, 5, 161, 33, 290, 418, 289, 417, 70, 2, 130, 262, 390, 514, 530, 642, 658, 10, 138, 258, 386};
        for (const std::uint16_t k : kCommon) {
            WGPURenderPipeline p = card_make(k, false);
            if (!p) return;
            {
                const std::lock_guard lock(g_card_mutex);
                if (g_card_edition != edition) break;
                g_card_pipelines[k].store(p, std::memory_order_release), ++made;
            }
            if (made == 6 && g_card_edition == edition) g_card_ready.store(true, std::memory_order_release);  // with the first three (and those of the marks) most can be drawn
        }
        {
            const std::lock_guard lock(g_card_mutex);
            if (g_card_edition == edition) g_card_ready.store(true, std::memory_order_release);
        }
        std::fprintf(stderr, "[card] %d drawing programs for the card's triangle hardware ready in %.0f ms\n", made, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
        g_card_done.store(true, std::memory_order_release);
        for (;;) {
            std::uint32_t key;
            {
                std::unique_lock lock(g_card_mutex);
                g_card_wake.wait(lock, [&] { return !g_card_wanted.empty() || g_card_edition != edition; });
                if (g_card_edition != edition) {
                    edition = g_card_edition;
                    break;
                }
                key = g_card_wanted.back();
                g_card_wanted.pop_back();
            }
            WGPURenderPipeline p = card_make(key, false);
            const std::lock_guard lock(g_card_mutex);
            if (g_card_edition == edition) g_card_pipelines[key].store(p, std::memory_order_release);
        }
      }
    });
    g_card_on = true;
    if (os::env("PS2_CARD_FINISH") == "1")  // the setup (--prepare-shaders): the program ends as soon as this is through
        for (int i = 0; i < 6000 && !g_card_done.load(std::memory_order_acquire); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    if (os::env("PS2_CARD_WAIT") == "1")  // for comparisons: from the first picture on
        for (int i = 0; i < 3000 && !g_card_ready.load(std::memory_order_acquire); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

// How the card draws what this set-up says, or kCardNo
std::uint32_t card_key(const std::uint32_t *s) {
    const std::uint32_t f = s[0], m = s[7];
    const auto no = [](const char *why) { g_card_why = why; return kCardNo; };
    if (f & (128u | 1024u | 4096u)) return no("a test or a change of the alpha that is there");
    if (!(f & 2048u) && (f & 8u)) return no("colours that wrap around");
    if ((m >> 28) & 2u) return no("every second line");
    if (s[4] != 0 && s[4] != 0xFF000000u) return no("some bits of the colour kept");
    std::uint32_t key = 0;
    if (s[4]) key |= kCardKeepAlpha;
    if (f & 512u) {
        const std::uint32_t test = (m >> 8) & 3u;
        if (!test) return no("nothing passes the depth test");
        key |= test | (f & 32u ? 0u : static_cast<std::uint32_t>(kCardZWrite));
    } else key |= 1;
    if ((f & 64u) && (m & 7u) != 1u) {
        const std::uint32_t fail = (m >> 4) & 3u;
        if (fail > 1) key |= kCardSoft | fail << 11;  // drawn twice: what fails keeps the alpha and the depth, or the whole colour
        if (fail == 1 && (key & kCardZWrite)) {
            if (m & 7u) key |= kCardSoft;                              // (here: drawn twice)
            else key = (key & ~static_cast<std::uint32_t>(kCardZWrite)) | kCardNever;  // none passes: all of it gives colour without depth
        } else if (fail == 1 && !(m & 7u)) key |= kCardNever;
    }
    if (f & 8u) {
        const std::uint32_t a = (m >> 12) & 3u, b = (m >> 14) & 3u, c = (m >> 16) & 3u, d = (m >> 18) & 3u;
        if (c == 1) {
            if (a || b < 2 || d != 1 || (key & (kCardSoft | kCardNever)) || (key & (kCardZTest | kCardZWrite)) == (3 | kCardZWrite)) return no("blending by the alpha that is there");
            return key | kCardByAlpha;
        }
        const bool mix = (a == 0 && b == 1 && d == 1) || (a == 1 && b == 0 && d == 0), plus = a == 0 && b >= 2 && d != 0, minus = a >= 2 && b == 0 && d == 1;
        if (!mix && !plus && !minus && !(a == b && d < 2)) {  // ((Cs - Cs) * C + Cs is no blending)
            static char text[64];
            std::snprintf(text, sizeof text, "blending %u %u %u %u fix %u", a, b, c, d, s[9]);
            return no(text);
        }
        if (minus) key |= kCardMinus;
        if (a == b && d == 1) key |= kCardKeepColor;  // nothing + Cd: only the alpha
    }
    return key;
}

// Two upright halves of one rectangle: the same box, and the corner that each lacks is opposite
bool card_halves(const std::uint32_t *a, const std::uint32_t *b) {
    if (a[0] != b[0] || (b[1] & kKindMask) || a[24] != b[24] || (b[25] | b[26]) << 1) return false;
    float box[2][4];
    int lacks[2] = {};
    for (int k = 0; k < 2; ++k) {
        float f[6];
        std::memcpy(f, (k ? b : a) + 4, sizeof f);
        box[k][0] = std::min({f[0], f[2], f[4]}), box[k][1] = std::min({f[1], f[3], f[5]}), box[k][2] = std::max({f[0], f[2], f[4]}), box[k][3] = std::max({f[1], f[3], f[5]});
        int has = 0;
        for (int c = 0; c < 6; c += 2) {
            const bool left = f[c] == box[k][0], right = f[c] == box[k][2], up = f[c + 1] == box[k][1], low = f[c + 1] == box[k][3];
            if (!(left || right) || !(up || low)) return false;
            has |= 1 << ((right ? 1 : 0) + (low ? 2 : 0));
        }
        lacks[k] = 15 & ~has;
    }
    return !std::memcmp(box[0], box[1], sizeof box[0]) && std::popcount(static_cast<unsigned>(lacks[0])) == 1 && std::popcount(static_cast<unsigned>(lacks[1])) == 1 &&
           ((lacks[0] | lacks[1]) == 9 || (lacks[0] | lacks[1]) == 6);
}

// PS2_CARD_RUNS=<file>: for every picture how many draw calls it took, for how many shapes, and why one ended: 0 a shape the quick way cannot do, 1 a texture that is not the card's own,
// 2 another way of blending or testing, 3 another set-up where what fails the alpha test is drawn as well
std::uint64_t *g_card_tell = nullptr;
void card_tell(std::size_t runs, std::uint32_t shapes) {
    static std::FILE *out = os::open(os::env("PS2_CARD_RUNS").c_str(), "w");
    static std::uint64_t frame = 0, sum[7] = {};
    if (frame_count() != frame) {
        if (out) std::fprintf(out, "%llu batches %llu calls %llu shapes %llu ends %llu %llu %llu %llu\n", static_cast<unsigned long long>(frame), static_cast<unsigned long long>(sum[0]), static_cast<unsigned long long>(sum[1]),
                              static_cast<unsigned long long>(sum[2]), static_cast<unsigned long long>(sum[3]), static_cast<unsigned long long>(sum[4]), static_cast<unsigned long long>(sum[5]), static_cast<unsigned long long>(sum[6])), std::fflush(out);
        frame = frame_count();
        std::fill(std::begin(sum), std::end(sum), 0);
    }
    ++sum[0], sum[1] += runs, sum[2] += shapes;
    for (int i = 0; i < 4; ++i) sum[3 + i] += g_card_tell[i], g_card_tell[i] = 0;
}

// A texture's size is a power of two, and what is really read of it is often less: the picture on the screen now, 640 x 224 dots called 1024 x 256, seems to reach
// into the one that is being drawn. Shape by shape: whether the texels it reads lie beside what the batch draws on (snapshot_batch says the same of the painter's)
bool card_apart(std::uint32_t prims, const Range &fb, const Range &z) {
    const Batch &b = g_batch;
    const auto written = [&](const Range &t) { return t.overlaps(fb.lo, fb.hi) || (b.zwrite && t.overlaps(z.lo, z.hi)); };
    static std::vector<std::uint8_t> asked;  // of every set-up: 0 not looked at, 1 all of its texture lies beside, 2 not all
    asked.assign(b.setups.size() / kSetupWords, 0);
    for (std::uint32_t i = 0; i < prims; ++i) {
        const std::uint32_t *rec = b.prims.data() + i * kPrimWords, *s = b.setups.data() + rec[0] * kSetupWords;
        if (!(s[0] & 2u)) continue;
        std::uint8_t &a = asked[rec[0]];
        const bool levels = b.any_mip && (rec[0] + 1) * kMipWords <= b.mips.size() && b.mips[rec[0] * kMipWords];
        if (!a) {
            const int wide = std::max(1 << (s[15] & 0xFFu), static_cast<int>(s[18] >> 16) + 1), high = std::max(1 << (s[15] >> 8), static_cast<int>(s[19] >> 16) + 1);
            a = levels || written(region(s[12], s[13], s[14], 0, 0, wide - 1, high - 1)) ? 2 : 1;
        }
        if (a == 1) continue;
        if (levels || region_repeat(s)) return false;
        int u0, v0, u1, v1, taps[4];
        if ((rec[1] & kKindMask) == 1u && sprite_rect(rec, s, static_cast<int>(rec[2] & 0xFFFFu), static_cast<int>(rec[2] >> 16), static_cast<int>(rec[3] & 0xFFFFu), static_cast<int>(rec[3] >> 16), taps))
            u0 = taps[0], v0 = taps[1], u1 = taps[2], v1 = taps[3];
        else read_rect(rec, s, u0, v0, u1, v1);
        if (written(region(s[12], s[13], s[14], u0, v0, u1, v1))) return false;
    }
    return true;
}

// The open batch goes to the card, or not (false)
bool card_batch(std::uint32_t prims) {
    Batch &b = g_batch;
    static std::uint64_t told[4] = {};
    static const bool tell = g_card_tell = os::env("PS2_CARD_RUNS").empty() ? nullptr : told;
    static_cast<void>(tell);
    if (!g_card_on || g_bench.capturing || !g_card_ready.load(std::memory_order_acquire)) return false;
    static const bool stat = !os::env("PS2_CARD_STAT").empty();
    static std::map<std::string, std::uint64_t> kept;
    const auto no = [&](const char *why) {
        if (stat) kept[why] += prims;
        return false;
    };
    if (stat && g_card_batches && frame_count() % 300 == 0) {
        static std::uint64_t told = 0;
        if (told != frame_count()) {
            told = frame_count();
            std::fprintf(stderr, "[card] %llu batches with %llu shapes so far, %llu textures unpacked;", static_cast<unsigned long long>(g_card_batches), static_cast<unsigned long long>(g_card_shapes), static_cast<unsigned long long>(g_card_unpacked));
            for (const auto &[why, n] : kept) std::fprintf(stderr, " %s: %llu;", why.c_str(), static_cast<unsigned long long>(n));
            std::fprintf(stderr, " textures not unpacked:");
            for (const auto &[why, n] : g_card_no_texture) std::fprintf(stderr, " %s: %llu;", why.c_str(), static_cast<unsigned long long>(n));
            std::fprintf(stderr, "\n");
        }
    }
    if (b.fpsm > PSMCT24 || !b.fbw) return no("a picture with 16 bits");
    if (b.zpsm == 0x30u && b.zte) return no("a depth of 32 bits");
    if (b.maxx >= static_cast<int>(b.fbw * 64)) return no("wider than its buffer");
    const Range fb = pages(b.fbp, b.fbw, b.fpsm, b.minx, b.miny, b.maxx, b.maxy), z = pages(b.zbp, b.fbw, b.zpsm, b.minx, b.miny, b.maxx, b.maxy);
    if (b.zte && fb.overlaps(z.lo, z.hi)) return no("picture and depth in one place");
    for (const Range &t : g_batch_reads)
        if (t.overlaps(fb.lo, fb.hi) || (b.zwrite && t.overlaps(z.lo, z.hi))) {
            if (!card_apart(prims, fb, z)) return no("reads what it draws");
            break;
        }
    const std::size_t setups = b.setups.size() / kSetupWords;
    static std::vector<std::uint32_t> keys;
    keys.resize(setups);
    const std::uint32_t mip = b.any_mip && b.mips.size() / kMipWords == setups ? kCardMip : 0;
    for (std::size_t i = 0; i < setups; ++i) {
        keys[i] = card_key(b.setups.data() + i * kSetupWords);
        if (keys[i] == kCardNo) return no(g_card_why);
        keys[i] |= mip;
        std::uint32_t pass[2];
        bool all = true;
        for (const std::uint32_t k : {keys[i], (keys[i] & ~static_cast<std::uint32_t>(kCardMip)) | kCardQuick})
            for (int j = 0, n = card_passes(k, pass); j < n; ++j) all = card_has(pass[j]) && all;
        if (!all) return no("its program is being made");
    }
    static const bool lines = os::env("PS2_CARD_LINES") != "0";
    for (std::uint32_t i = 0; i < prims; ++i)
        if ((b.prims[i * kPrimWords + 1] & kKindMask) > (lines ? 2u : 1u)) return no("lines and points");
    // Which way each shape goes, if its texture is one of the card's: triangles the quick way, upright rectangles (vs_card) and sprites too when vs_quick can do them. A texture no quick shape
    // reads is not unpacked.
    enum Way : std::uint8_t { kExact, kRectangle, kTriangle };
    // Where a palette has no entry that fails the alpha test, what fails is nothing: such shapes need no second time, and their set-ups can share one draw call (soldiers and most of the land).
    static std::vector<std::uint32_t> solid;  // the lowest alpha of a corner with which that is so, 256: never
    solid.assign(setups, 256);
    static const bool solids = os::env("PS2_CARD_SOLID") != "0";
    for (std::size_t i = 0; solids && g_dec_on && i < setups; ++i) {
        const std::uint32_t *w = b.setups.data() + i * kSetupWords, test = w[7] & 7u, function = (w[7] >> 20) & 3u;
        if (!(keys[i] & kCardSoft) || (keys[i] & kCardNever) || (test != 5 && test != 6)) continue;
        const std::uint32_t least = w[8] + (test == 6 ? 1 : 0);
        if (!(w[0] & 2u) || !(w[0] & 8192u)) solid[i] = least + 1;  // the corners' own alpha (one more than needed, here and below: what lies between two corners or texels may be rounded down)
        else if (const std::uint32_t a = palette_alpha(w); a > least && function < 2) solid[i] = function ? 0 : ((least + 1) * 128 + a - 1) / a;
    }
    static std::vector<std::uint8_t> ways, uses;
    ways.resize(prims), uses.assign(setups, 0);
    static const bool chance = os::env("PS2_CARD_CHANCE") != "0";
    for (std::uint32_t i = 0; i < prims; ++i) {
        std::uint32_t *rec = b.prims.data() + i * kPrimWords;
        const std::uint32_t *s = b.setups.data() + rec[0] * kSetupWords;
        if (solid[rec[0]] < 256 && ((rec[1] & kKindMask) || std::min({rec[12] >> 24, rec[13] >> 24, rec[14] >> 24}) < solid[rec[0]])) solid[rec[0]] = 256;
        const auto same = [&](int x, int y) { return rec[x] == rec[y]; };
        Way way = kTriangle;
        if ((rec[1] & (kKindMask | kUpscaledSource)) == 1u) {  // a sprite: flat_corner does those with art of the game's own that is smoothed, and plain ones
            static const bool flats = os::env("PS2_CARD_FLAT") != "0";
            float f[4];
            std::memcpy(f, rec + 4, sizeof f);
            const std::uint32_t psm = s[14];
            const bool art = psm == PSMT8 || psm == PSMT4 || psm == 0x1Bu || psm == 0x24u || psm == 0x2Cu;
            way = flats && f[2] > 0.0f && f[3] > 0.0f && !(mip && b.mips[rec[0] * kMipWords]) && (!(s[0] & 2u) || ((s[0] & 16u) && (s[0] & 16384u) && art)) ? kRectangle : kExact;
        } else if (rec[1] & (kKindMask | kUpscaledSource)) way = kExact;
        else if (g_scale > 1 && (s[0] & 2u) && !((rec[25] | rec[26]) << 1) && (same(5, 7) || same(7, 9) || same(9, 5)) && (same(4, 6) || same(6, 8) || same(8, 4))) {
            // (vs_quick does these when their texels run along the sides, all at one distance)
            float f[24];
            std::memcpy(f, rec + 4, sizeof f);
            const auto along = [&](int v) { return std::fabs(((f[3] - f[5]) * f[11 + v] + (f[5] - f[1]) * f[14 + v] + (f[1] - f[3]) * f[17 + v]) * f[6]); };
            const auto across = [&](int v) { return std::fabs(((f[4] - f[2]) * f[11 + v] + (f[0] - f[4]) * f[14 + v] + (f[2] - f[0]) * f[17 + v]) * f[6]); };
            const float w = s[0] & 16u ? 0.0625f : static_cast<float>(1u << (s[15] & 0xFFu)), h = s[0] & 16u ? 0.0625f : static_cast<float>(1u << (s[15] >> 8));
            const bool even = s[0] & 16u || (same(17, 20) && same(20, 23) && f[13] == 1.0f), straight = along(1) * h < 0.001f && across(0) * w < 0.001f, turned = along(0) * w < 0.001f && across(1) * h < 0.001f;
            way = !even || (!straight && !turned) || (mip && b.mips[rec[0] * kMipWords]) ? kExact : kRectangle;
            // A soldier far away is made of triangles of a pixel or two: their corners stand in line by chance, and at one depth. Every such triangle ended a draw call and the next one began
            // another (45,000 for one picture with everything at its largest). Half of a rectangle is only what has its other half beside it.
            const bool small = std::max({f[0], f[2], f[4]}) - std::min({f[0], f[2], f[4]}) < 3.0f && std::max({f[1], f[3], f[5]}) - std::min({f[1], f[3], f[5]}) < 3.0f;  // (two of them side by side are no rarity)
            if (way == kExact && chance && (small || (!(i && card_halves(rec, rec - kPrimWords)) && !(i + 1 < prims && card_halves(rec, rec + kPrimWords))))) way = kTriangle, rec[1] |= kByChance;
        }
        ways[i] = way;
        uses[rec[0]] = std::max<std::uint8_t>(uses[rec[0]], way);
    }
    for (std::size_t i = 0; i < setups; ++i)
        if (solid[i] < 256) keys[i] &= ~static_cast<std::uint32_t>(kCardSoft | kCardFail);  // (the program of the first of the two)
    drop_stream();
    finish_tiles(false);
    const std::uint32_t setup_offset = arena_append(b.setups.data(), b.setups.size() * 4);
    const std::uint32_t mip_offset = mip ? arena_append(b.mips.data(), b.mips.size() * 4) : 0xFFFFFFFFu;
    static std::vector<std::uint32_t> textures;
    textures.resize(setups);
    static const bool own = os::env("PS2_CARD_TEXTURES") != "0";
    static std::vector<float> reaches;  // of every set-up, once one of them is asked for
    reaches.clear();
    const auto reach_of = [&](std::size_t setup) {
        if (reaches.empty()) {
            reaches.assign(setups, 0.0f);
            for (std::uint32_t i = 0; i < prims; ++i) {
                const std::uint32_t *rec = b.prims.data() + i * kPrimWords, *s = b.setups.data() + rec[0] * kSetupWords;
                if (ways[i] == kExact || !(s[0] & 2u)) continue;
                float f[9];
                std::memcpy(f, rec + 15, sizeof f);
                float &most = reaches[rec[0]];
                for (int c = 0; c < 9; c += 3) {
                    const float v = s[0] & 16u ? f[c + 1] / 16.0f : f[c + 2] > 0.0f ? f[c + 1] / f[c + 2] * static_cast<float>(1u << (s[15] >> 8)) : 1e9f;
                    most = v < 1e9f ? std::max(most, v) : 1e9f;  // (also what is no number)
                }
            }
        }
        return static_cast<std::uint32_t>(std::min(reaches[setup], 1e6f)) + 2u;  // a smooth one reads the row after it
    };
    for (std::size_t i = 0; i < setups; ++i)
        textures[i] = !own || !g_dec_on || uses[i] == kExact ? kCardNo : card_texture(b.setups.data() + i * kSetupWords, setup_offset + static_cast<std::uint32_t>(i * kSetupWords),
                                                                     mip ? b.mips.data() + i * kMipWords : nullptr, mip_offset + static_cast<std::uint32_t>(i * kMipWords), [&] { return reach_of(i); });
    const std::uint32_t textures_offset = arena_append(textures.data(), textures.size() * 4);
    const auto key_of_shape = [&](std::uint32_t i) {
        const std::uint32_t setup = b.prims[i * kPrimWords], key = keys[setup];
        return ways[i] == kExact || textures[setup] == kCardNo ? key : (key & ~static_cast<std::uint32_t>(kCardMip)) | kCardQuick | ((b.prims[i * kPrimWords + 1] & kKindMask) ? kCardFlat : 0u);
    };
    CardJob job;
    struct Box {
        std::uint32_t x0 = 0xFFFF, y0 = 0xFFFF, x1 = 0, y1 = 0;  // console pixels
        void add(const std::uint32_t *rec) {
            const std::uint32_t l = rec[2] & 0xFFFFu, t = rec[2] >> 16, r = rec[3] & 0xFFFFu, d = rec[3] >> 16;
            if (r >= l && d >= t) x0 = std::min(x0, l), y0 = std::min(y0, t), x1 = std::max(x1, r), y1 = std::max(y1, d);
        }
        bool meets(const Box &o) const { return x0 <= o.x1 + 1 && o.x0 <= x1 + 1 && y0 <= o.y1 + 1 && o.y0 <= y1 + 1; }
    };
    static std::vector<Box> drawn;
    // What fails the alpha test is the soft rim of something cut out: a hair, a leaf, the hem of a coat. It gives a share of its colour and no depth. Strictly each set-up is drawn whole
    // before the next one, and every part of every soldier is a set-up of its own: thousands of draw calls. All of what passes first and then all of the rims is the same but where a rim lies in
    // front of what comes later: there the rim now stays, and the original drew over it.
    static const bool loose_on = os::env("PS2_CARD_LOOSE") != "0";
    static std::vector<std::uint8_t> loose;
    loose.assign(setups, 0);
    for (std::size_t i = 0; loose_on && i < setups; ++i) {
        const std::uint32_t *w = b.setups.data() + i * kSetupWords, test = w[7] & 7u;
        loose[i] = (keys[i] & kCardSoft) && !(keys[i] & (kCardFail | kCardNever)) && (test == 5 || test == 6) && (w[0] & 8u) && ((w[7] >> 12) & 0xFFu) == 0x44u;
    }
    static const bool share = os::env("PS2_CARD_SHARE") != "0";
    for (std::uint32_t i = 0; i < prims;) {
        const std::uint32_t *rec = b.prims.data() + i * kPrimWords;
        const std::uint32_t key = key_of_shape(i), from = i;
        const bool twice = key & kCardSoft;
        std::uint32_t setup = rec[0];
        Box here;
        if (twice) here.add(rec), drawn.clear();
        while (++i < prims) {
            const std::uint32_t *next = b.prims.data() + i * kPrimWords;
            if (key_of_shape(i) != key || (key & kCardByAlpha)) break;  // (such a one may have changed the alpha the next goes by)
            if (!twice || (loose[rec[0]] && loose[next[0]])) continue;
            if (next[0] == setup) {
                here.add(next);
                continue;
            }
            // Another set-up. First all of it that passes the test, then what fails: put together, what fails of the one would be drawn after what passes of the other. That is the same picture
            // where they do not lie on one another, two soldiers side by side
            drawn.push_back(here);
            if (!share || drawn.size() > 64) break;
            std::uint32_t end = i;
            here = {}, setup = next[0];
            for (; end < prims && b.prims.data()[end * kPrimWords] == setup && key_of_shape(end) == key; ++end) here.add(b.prims.data() + end * kPrimWords);
            bool meets = false;
            for (const Box &o : drawn) meets = meets || here.meets(o);
            if (meets) break;
            i = end - 1;
        }
        std::uint32_t pass[2];
        for (int k = 0, n = card_passes(key, pass); k < n; ++k) job.runs.push_back({from, i - from, pass[k] | (key & kCardFlat)});
        if (g_card_tell && i < prims) {  // why it ends here
            const std::uint32_t next = key_of_shape(i);
            ++g_card_tell[next == key ? 3 : ((next ^ key) & ~static_cast<std::uint32_t>(kCardQuick | kCardMip)) ? 2 : ways[i] == kExact || ways[from] == kExact ? 0 : 1];
        }
    }
    if (g_card_tell) card_tell(job.runs.size(), prims);
    job.width = b.fbw * 64 * g_scale, job.height = (b.maxy < 512 ? 512u : 2048u) * g_scale;
    job.x = static_cast<std::uint32_t>(b.minx) * g_scale, job.y = static_cast<std::uint32_t>(b.miny) * g_scale;
    job.w = static_cast<std::uint32_t>(b.maxx - b.minx + 1) * g_scale, job.h = static_cast<std::uint32_t>(b.maxy - b.miny + 1) * g_scale;
    job.param = push_params({0, static_cast<std::uint32_t>(b.prims.begin), setup_offset, 0, 0, 0, 0, 0, 0, mip_offset, b.zwrite ? 1u : 0u, 0, job.x, job.y, job.w, job.h});
    g_param_records[job.param][22] = ps2::graphics_settings().texture_filter ? 1u << ps2::graphics_settings().texture_filter : 0u;  // TEXTURE FILTER: the most readings for a dot
    g_param_records[job.param][28] = job.width, g_param_records[job.param][29] = job.height;
    if (g_fx_row && b.zbp == g_fx_zbp && b.fbw == g_fx_fbw) {
        g_param_records[job.param][20] = g_fx_people ? 2u : 1u, g_param_records[job.param][21] = g_fx_row;
        job.marks = b.zwrite;
    }
    g_param_records[job.param][26] = textures_offset, g_param_records[job.param][27] = b.setups[23];
    g_shape_params.push_back(job.param);
    note_raster(prims, 0, 0, 0);
    static const std::size_t over = static_cast<std::size_t>(std::atoll(os::env("PS2_CARD_LIST_OVER").c_str()));
    if (static const std::uint64_t at = static_cast<std::uint64_t>(std::atoll(os::env("PS2_CARD_LIST").c_str())); (at && frame_count() == at) || (over && job.runs.size() > over)) {  // one line for each kind of run of a batch, in one picture or (PS2_CARD_LIST_OVER) whenever there are more runs than so many
        std::fprintf(stderr, "[card] batch of %u shapes, %zu set-ups, %zu runs, box %u x %u\n", prims, setups, job.runs.size(), job.w, job.h);
        std::map<std::string, std::array<std::uint64_t, 3>> kinds;
        for (const CardRun &r : job.runs) {
            const std::uint32_t *rec = b.prims.data() + r.first * kPrimWords, *s = b.setups.data() + rec[0] * kSetupWords;
            char text[240];
            std::snprintf(text, sizeof text, "%s, key %02X alpha test %u ref %u fail %u%s, blend %u%u%u%u%s fix %u, texture %u, lowest alpha %u function %u tcc %u corners %u", (rec[1] & kKindMask) == 1u ? "sprite" : ways[r.first] == kExact ? "exact" : textures[rec[0]] == kCardNo ? "no texture" : "quick", r.key, s[7] & 7, s[8], (s[7] >> 4) & 3, s[0] & 64 ? "" : " (off)", (s[7] >> 12) & 3, (s[7] >> 14) & 3, (s[7] >> 16) & 3,
                          (s[7] >> 18) & 3, s[0] & 8 ? "" : " (off)", s[9], s[14], palette_alpha(s), (s[7] >> 20) & 3, s[0] & 8192 ? 1 : 0, rec[12] >> 24);
            auto &k = kinds[text];
            ++k[0], k[1] += r.count;
            for (std::uint32_t i = r.first; i < r.first + r.count; ++i) {
                const std::uint32_t *q = b.prims.data() + i * kPrimWords;
                const int wide = static_cast<int>(q[3] & 0xFFFFu) - static_cast<int>(q[2] & 0xFFFFu) + 1, high = static_cast<int>(q[3] >> 16) - static_cast<int>(q[2] >> 16) + 1;  // (none: it lies between two pixels)
                if (wide > 0 && high > 0) k[2] += static_cast<std::uint64_t>(wide) * static_cast<std::uint64_t>(high);
            }
        }
        for (const auto &[text, k] : kinds) std::fprintf(stderr, "[card]   %5llu runs %6llu shapes, boxes %.1f pictures: %s\n", static_cast<unsigned long long>(k[0]), static_cast<unsigned long long>(k[1]), static_cast<double>(k[2]) / (640.0 * 448.0), text.c_str());
    }
    ++g_card_batches, g_card_shapes += prims;
    g_commands.push_back({kCard, static_cast<std::uint32_t>(g_card_jobs.size()), 0, job.param});
    g_reads.push_back(batch_reads(std::any_of(job.runs.begin(), job.runs.end(), [](const CardRun &r) { return !(r.key & kCardQuick); })));  // (late.inl)
    g_commands.back().reads = static_cast<std::uint32_t>(g_reads.size());
    job.fbp = b.fbp, job.fbw = b.fbw, job.fpsm = b.fpsm, job.zbp = b.zbp, job.zpsm = b.zpsm, job.zwrite = b.zwrite, job.depth = b.zte;
    g_card_jobs.push_back(std::move(job));
    mark_rendered(fb);
    if (b.zwrite) mark_rendered(z);
    if (g_dec_on) {
        stamp_pages(fb, true);
        if (b.zwrite) stamp_pages(z, true);
    }
    b.prims.commit();
    reset_batch();
    // One command list has room for so many passes only (wgpu: "Not enough memory left"); a film with hundreds of pieces that read what was drawn came past it
    static const std::size_t most = os::env("PS2_CARD_MOST").empty() ? 96 : static_cast<std::size_t>(std::atoi(os::env("PS2_CARD_MOST").c_str()));
    static std::size_t largest = 0;
    if (stat && g_card_jobs.size() > largest) largest = g_card_jobs.size(), std::fprintf(stderr, "[card] %zu batches in one submit, frame %llu\n", largest, static_cast<unsigned long long>(frame_count()));
    if (g_card_jobs.size() >= most) submit(nullptr);
    return true;
}

// Which batches of a submit find the picture still on the card, from the batch before: nothing in between touched its place in memory. Only what is new to it has to be brought there, and it goes
// back once, after the last one.
void card_plan(bool together) {
    if (static const std::uint64_t from = static_cast<std::uint64_t>(std::atoll(os::env("PS2_CARD_SUBMITS").c_str())); from && frame_count() >= from) {  // what a submit holds
        std::map<int, int> kinds;
        for (const Command &c : g_commands) ++kinds[c.pipeline];
        std::fprintf(stderr, "[card] submit in frame %llu: %zu commands (", static_cast<unsigned long long>(frame_count()), g_commands.size());
        for (const auto &[k, n] : kinds) std::fprintf(stderr, "%d: %d, ", k, n);
        std::fprintf(stderr, ") arena %zu shapes %zu words, targets", g_arena.size(), g_shapes.begin);
        for (const CardJob &j : g_card_jobs) std::fprintf(stderr, " %ux%u at %u,%u %ux%u %zu runs;", j.width, j.height, j.x, j.y, j.w, j.h, j.runs.size());
        std::fprintf(stderr, "\n"), std::fflush(stderr);
    }
    if (g_card_jobs.empty()) return;
    const auto same = [](const CardJob &a, const CardJob &b) { return a.fbp == b.fbp && a.fbw == b.fbw && a.fpsm == b.fpsm && (!a.depth || !b.depth || (a.zbp == b.zbp && a.zpsm == b.zpsm)); };
    std::vector<std::uint32_t> group;
    std::uint32_t lead = 0;  // the one whose depth buffer counts
    std::uint32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool zwrite = false;
    const auto box = [&](const CardJob &j) { x0 = std::min(x0, j.x), y0 = std::min(y0, j.y), x1 = std::max(x1, j.x + j.w), y1 = std::max(y1, j.y + j.h); };
    const auto finish = [&] {
        if (group.empty()) return;
        std::uint32_t height = 0;
        for (const std::uint32_t i : group) height = std::max(height, g_card_jobs[i].height);
        for (const std::uint32_t i : group) {
            CardJob &j = g_card_jobs[i];
            j.load = i == group.front(), j.store = i == group.back(), j.height = height;
            j.lx = x0, j.ly = y0, j.lw = x1 - x0, j.lh = y1 - y0;
            if (j.load) j.frame = g_card_jobs[lead].param;
            if (j.store) j.back = g_card_jobs[lead].param;
            g_param_records[j.param][29] = height;
        }
        std::uint32_t first = kCardNo, end = kCardNo;
        for (const std::uint32_t i : group) {
            CardJob &j = g_card_jobs[i];
            j.first_marks = j.last_marks = false;
            if (j.marks) first = first == kCardNo ? i : first, end = i;
        }
        if (first != kCardNo) g_card_jobs[first].first_marks = true, g_card_jobs[end].last_marks = true, g_card_jobs[end].back = g_card_jobs[lead].param;
        auto &last = g_param_records[g_card_jobs[lead].param];
        last[10] = zwrite, last[12] = x0, last[13] = y0, last[14] = x1 - x0, last[15] = y1 - y0;
        group.clear();
    };
    for (std::size_t at = 0; at < g_commands.size(); ++at) {
        const Command &c = g_commands[at];
        if (c.pipeline == kUpload && !c.x) continue;  // (left out: late.inl)
        if (c.pipeline == kCard) {
            const CardJob &j = g_card_jobs[c.x];
            if (!group.empty() && (!together || !same(g_card_jobs[lead], j))) finish();
            if (group.empty()) x0 = j.x, y0 = j.y, x1 = j.x + j.w, y1 = j.y + j.h, zwrite = false, lead = c.x;
            else if (j.depth && !g_card_jobs[lead].depth) lead = c.x;
            box(j), zwrite = zwrite || j.zwrite;
            group.push_back(c.x);
            continue;
        }
        if (group.empty() || c.pipeline == kUnpack || c.pipeline == kDecode) continue;  // (a texture of the card's own is never made from a picture)
        if (c.pipeline == kUpload || c.pipeline == kLoadClut) {  // harmless when it lies beside the picture and its depth, as far as any batch still to come draws on them
            const CardJob &j = g_card_jobs[lead];
            std::uint32_t right = x1, low = y1;
            for (std::size_t k = at + 1; k < g_commands.size(); ++k)
                if (g_commands[k].pipeline == kCard && same(j, g_card_jobs[g_commands[k].x])) right = std::max(right, g_card_jobs[g_commands[k].x].x + g_card_jobs[g_commands[k].x].w), low = std::max(low, g_card_jobs[g_commands[k].x].y + g_card_jobs[g_commands[k].x].h);
            const Range place{static_cast<std::uint64_t>(c.lo) << 13, static_cast<std::uint64_t>(c.hi) << 13};
            const Range picture = pages(j.fbp, j.fbw, j.fpsm, 0, 0, static_cast<int>((right - 1) / g_scale), static_cast<int>((low - 1) / g_scale));
            const Range depth = pages(j.zbp, j.fbw, j.zpsm, 0, 0, static_cast<int>((right - 1) / g_scale), static_cast<int>((low - 1) / g_scale));
            if (!place.overlaps(picture.lo, picture.hi) && !place.overlaps(depth.lo, depth.hi) && picture.hi <= kMemorySize && depth.hi <= kMemorySize) continue;
            static const std::uint64_t why = static_cast<std::uint64_t>(std::atoll(os::env("PS2_CARD_SUBMITS").c_str()));
            if (why && frame_count() >= why)
                std::fprintf(stderr, "[card] command %zu (%s, pages %X to %X) ends a group of %zu: picture %llX to %llX, depth %llX to %llX%s\n", at, c.pipeline == kUpload ? "upload" : "palette", c.lo, c.hi, group.size(),
                             static_cast<unsigned long long>(picture.lo >> 13), static_cast<unsigned long long>(picture.hi >> 13), static_cast<unsigned long long>(depth.lo >> 13), static_cast<unsigned long long>(depth.hi >> 13), j.depth ? "" : " (not used)");
        }
        finish();
    }
    finish();
}

void card_targets(std::uint32_t width, std::uint32_t height) {
    if (g_card_color && width <= g_card_width && height <= g_card_height) return;
    if (g_card_color) {
        wgpuTextureViewRelease(g_card_color_view), wgpuTextureViewRelease(g_card_depth_view), wgpuTextureRelease(g_card_color), wgpuTextureRelease(g_card_depth);
        wgpuBindGroupRelease(g_card_store_group);
    }
    g_card_width = std::max(g_card_width, width), g_card_height = std::max(g_card_height, height);
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
    td.size = {g_card_width, g_card_height, 1};
    td.format = WGPUTextureFormat_RGBA8Unorm;
    g_card_color = wgpuDeviceCreateTexture(g_device, &td), g_card_color_view = wgpuTextureCreateView(g_card_color, nullptr);
    td.format = WGPUTextureFormat_Depth32Float;
    g_card_depth = wgpuDeviceCreateTexture(g_device, &td), g_card_depth_view = wgpuTextureCreateView(g_card_depth, nullptr);
    WGPUBindGroupEntry e[2] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    e[0].binding = 0, e[0].textureView = g_card_color_view, e[1].binding = 1, e[1].textureView = g_card_depth_view;
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = g_card_store_layout, d.entryCount = 2, d.entries = e;
    g_card_store_group = wgpuDeviceCreateBindGroup(g_device, &d);
}

WGPUBindGroup card_group_of(WGPUBuffer params, WGPUBuffer data) {
    WGPUBindGroupEntry e[8] = {};
    const WGPUBuffer buffers[8] = {g_vram, g_tables, params, data, g_clut, g_scratch, g_cache, g_decoded};
    for (std::uint32_t i = 0; i < 8; ++i) e[i] = WGPU_BIND_GROUP_ENTRY_INIT, e[i].binding = i, e[i].buffer = buffers[i], e[i].size = i == 2 ? kParamStride : WGPU_WHOLE_SIZE;
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = g_card_layout, d.entryCount = 8, d.entries = e;
    return wgpuDeviceCreateBindGroup(g_device, &d);
}

void card_encode(WGPUCommandEncoder enc, const CardJob &job, int stamp = -1) {
    card_targets(job.width, job.height);
    if (g_card_group_stale) {
        if (g_card_group) wgpuBindGroupRelease(g_card_group);
        g_card_group = card_group_of(g_params, g_data);
        g_card_group_stale = false;
    }
    WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    color.view = g_card_color_view, color.loadOp = job.load ? WGPULoadOp_Clear : WGPULoadOp_Load, color.storeOp = WGPUStoreOp_Store;
    WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    depth.view = g_card_depth_view, depth.depthLoadOp = job.load ? WGPULoadOp_Clear : WGPULoadOp_Load, depth.depthStoreOp = WGPUStoreOp_Store, depth.depthClearValue = 0.0f;
    WGPUPassTimestampWrites begin = WGPU_PASS_TIMESTAMP_WRITES_INIT, end = WGPU_PASS_TIMESTAMP_WRITES_INIT;
    begin.querySet = end.querySet = g_profile_queries;
    begin.beginningOfPassWriteIndex = static_cast<std::uint32_t>(stamp), begin.endOfPassWriteIndex = WGPU_QUERY_SET_INDEX_UNDEFINED;
    end.beginningOfPassWriteIndex = WGPU_QUERY_SET_INDEX_UNDEFINED, end.endOfPassWriteIndex = static_cast<std::uint32_t>(stamp + 1);
    WGPURenderPassDescriptor rd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rd.colorAttachmentCount = 1, rd.colorAttachments = &color, rd.depthStencilAttachment = &depth;
    if (stamp >= 0 && !job.store) begin.endOfPassWriteIndex = static_cast<std::uint32_t>(stamp + 1);
    if (stamp >= 0) rd.timestampWrites = &begin;
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rd);
    wgpuRenderPassEncoderSetViewport(pass, 0.0f, 0.0f, static_cast<float>(job.width), static_cast<float>(job.height), 0.0f, 1.0f);
    if (job.load) wgpuRenderPassEncoderSetScissorRect(pass, job.lx, job.ly, job.lw, job.lh);
    const std::uint32_t offset = job.param * kParamStride;
    wgpuRenderPassEncoderSetBindGroup(pass, 0, g_card_group, 1, &offset);
    wgpuRenderPassEncoderSetBindGroup(pass, 1, g_card_textures_group, 0, nullptr);
    if (job.load) {
        const std::uint32_t from = job.frame * kParamStride;
        wgpuRenderPassEncoderSetPipeline(pass, g_card_load);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, g_card_group, 1, &from);
        wgpuRenderPassEncoderDraw(pass, 3, 1, 0, 0);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, g_card_group, 1, &offset);
    }
    wgpuRenderPassEncoderSetScissorRect(pass, job.x, job.y, job.w, job.h);
    std::uint32_t key = kCardNo;
    for (const CardRun &r : job.runs) {
        if ((r.key & ~kCardFlat) != key) wgpuRenderPassEncoderSetPipeline(pass, g_card_pipelines[key = r.key & ~kCardFlat].load(std::memory_order_relaxed));
        const std::uint32_t corners = (r.key & (kCardQuick | kCardFlat)) == kCardQuick ? 3 : 6;
        wgpuRenderPassEncoderDraw(pass, r.count * corners, 1, r.first * corners + (r.key & kCardFlat ? kFlatCorners : 0u), 0);
    }
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    if (job.marks) {
        if (!g_card_marks || g_card_marks_width < g_card_width || g_card_marks_height < g_card_height) {
            if (g_card_marks) wgpuTextureViewRelease(g_card_marks_view), wgpuTextureRelease(g_card_marks), wgpuBindGroupRelease(g_card_marks_group);
            WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
            td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
            td.size = {g_card_marks_width = g_card_width, g_card_marks_height = g_card_height, 1};
            td.format = WGPUTextureFormat_R32Uint;
            g_card_marks = wgpuDeviceCreateTexture(g_device, &td), g_card_marks_view = wgpuTextureCreateView(g_card_marks, nullptr);
            WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
            e.binding = 2, e.textureView = g_card_marks_view;
            WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
            d.layout = g_card_marks_layout, d.entryCount = 1, d.entries = &e;
            g_card_marks_group = wgpuDeviceCreateBindGroup(g_device, &d);
        }
        color.view = g_card_marks_view, color.loadOp = job.first_marks ? WGPULoadOp_Clear : WGPULoadOp_Load;
        color.clearValue = {1.0, 0, 0, 0};  // "nothing drawn": no shape has this number. (The largest number there is does not survive: Direct3D takes it as a float)
        depth.depthLoadOp = WGPULoadOp_Load;
        rd.timestampWrites = nullptr;
        pass = wgpuCommandEncoderBeginRenderPass(enc, &rd);
        wgpuRenderPassEncoderSetViewport(pass, 0.0f, 0.0f, static_cast<float>(job.width), static_cast<float>(job.height), 0.0f, 1.0f);
        wgpuRenderPassEncoderSetScissorRect(pass, job.x, job.y, job.w, job.h);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, g_card_group, 1, &offset);
        wgpuRenderPassEncoderSetBindGroup(pass, 1, g_card_textures_group, 0, nullptr);
        int current = -1;
        std::uint32_t first = 0, count = 0;  // (what passed of one set-up and of the next is one piece here: what failed in between is left out)
        const auto draw = [&] {
            const std::uint32_t corners = current == 0 ? 3 : 6;
            if (count) wgpuRenderPassEncoderDraw(pass, count * corners, 1, first * corners, 0);
            count = 0;
        };
        for (const CardRun &r : job.runs) {
            if (!(r.key & kCardZWrite) || (r.key & (kCardKeepAlpha | kCardKeepColor)) == (kCardKeepAlpha | kCardKeepColor)) continue;
            const int want = r.key & kCardFlat ? 1 : r.key & kCardQuick ? 0 : r.key & kCardMip ? 2 : 1;
            if (want == current && count && r.first == first + count) {
                count += r.count;
                continue;
            }
            draw();
            if (want != current) wgpuRenderPassEncoderSetPipeline(pass, g_card_mark[current = want]);
            first = r.first, count = r.count;
        }
        draw();
        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
        if (job.last_marks) {
            const std::uint32_t to = job.back * kParamStride;
            WGPUComputePassEncoder keep = wgpuCommandEncoderBeginComputePass(enc, nullptr);
            wgpuComputePassEncoderSetPipeline(keep, g_card_store_marks);
            wgpuComputePassEncoderSetBindGroup(keep, 0, g_group, 1, &to);
            wgpuComputePassEncoderSetBindGroup(keep, 1, g_card_marks_group, 0, nullptr);
            wgpuComputePassEncoderDispatchWorkgroups(keep, (job.lw + 7) / 8, (job.lh + 7) / 8, 1);
            wgpuComputePassEncoderEnd(keep);
            wgpuComputePassEncoderRelease(keep);
        }
    }
    if (!job.store) return;
    WGPUComputePassDescriptor cd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    if (stamp >= 0) cd.timestampWrites = &end;
    WGPUComputePassEncoder store = wgpuCommandEncoderBeginComputePass(enc, &cd);
    wgpuComputePassEncoderSetPipeline(store, g_card_store);
    const std::uint32_t to = job.back * kParamStride;
    wgpuComputePassEncoderSetBindGroup(store, 0, g_group, 1, &to);
    wgpuComputePassEncoderSetBindGroup(store, 1, g_card_store_group, 0, nullptr);
    wgpuComputePassEncoderDispatchWorkgroups(store, (job.lw + 7) / 8, (job.lh + 7) / 8, 1);
    wgpuComputePassEncoderEnd(store);
    wgpuComputePassEncoderRelease(store);
}
