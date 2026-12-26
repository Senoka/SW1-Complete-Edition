// Part of gpu.cpp, after fx.inl: UPSCALING (FSR, DLSS) and the TAA of ANTI ALIASING.
//
// All of them gather the picture over several frames. For that the scene is drawn a little to the side each frame, by less than a dot
// (up_shift), and every dot needs to know where it was in the frame before: for the scenery that follows from the camera, for people from
// their own triangles, found again in the frame before (people.inl). TAA then works at the size the game is drawn in (fx.wgsl, `steady`);
// FSR and DLSS make a picture of the window's size from it (swce_upscaler.dll, tools/upscaler), which up_present() lays under what the
// game draws on top afterwards: the HUD.

bool g_up_people = false;              // the people are being drawn, and wanted
bool g_up_moving = false;              // the scene is drawn to the side
// The game draws every picture in one place (home). As the next one begins it copies it to where the console shows it.
std::uint32_t g_up_home = ~0u, g_up_fbw = 0, g_up_step = 0;
bool g_up_done = false;                // the scene is complete: what comes now is the HUD
std::uint32_t g_up_scene = 0;          // counts the scenes
struct UpShown {
    std::uint32_t fbp = ~0u, scene = 0;
} g_up_shown;                          // the last copy: where to, and which scene
int g_up_side[2] = {0, 0};             // how far to the side, in sixteenths of a dot of the console
std::uint64_t g_up_serial = 0;         // the frame of the last scene
bool g_up_split = false;               // two players' views in one picture: no upscaling

constexpr int kUpTaa = 3;  // FxJob::up: 1 FSR, 2 DLSS (upscaler.h), 3 our own at the game's size

struct UpSlot {  // two scenes: the one on the screen, and the next
    std::uint32_t scene = 0, w = 0, h = 0, out_w = 0, out_h = 0;
    std::uint64_t frame = 0;
    bool good = false;
    float sharpen = 0, grain = 0;
    WGPUTexture color = nullptr, out = nullptr;
    WGPUTextureView color_view = nullptr, out_view = nullptr;
    WGPUBindGroup group = nullptr;
} g_up_slots[2];
struct UpPending {
    int slot = -1, kind = 0;
    float shift[2] = {}, near_plane = 0, fov = 0;
    bool reset = false;
    bool behind = false;  // before the game's own (between.hpp)
} g_up_pending;
WGPUTexture g_up_depth = nullptr, g_up_motion = nullptr;
WGPUTextureView g_up_depth_view = nullptr, g_up_motion_view = nullptr;
std::uint32_t g_up_w = 0, g_up_h = 0;
WGPURenderPipeline g_up_blit = nullptr;
WGPUBindGroupLayout g_up_layout = nullptr;
WGPUBuffer g_up_params = nullptr;

// Asks beside the game what this PC can do, once the card is known. The answer goes to the menu (effects.hpp).
void up_ask() {
#ifdef _WIN32
    static bool asked = false;
    if (asked || !g_device) return;
    asked = true;
    std::thread([device = wgpuDeviceGetD3D12Device(g_device), queue = wgpuDeviceGetD3D12Queue(g_device)] { ps2::effects::set_upscalers(upscaler_load(device, queue)); }).detach();
#endif
}

// What the settings ask for and this card can do: 0 nothing, 1 FSR, 2 DLSS, 3 TAA.
int up_kind(const E::Values &on) {
    if (g_up_split) return 0;
    const int want = ps2::effects::upscaling();
    if (want && ps2::effects::upscalers() & 1u << want) return want;
    return on[E::kEdges] == 2 ? kUpTaa : 0;
}

void up_drop(UpSlot &s) {
    if (s.group) wgpuBindGroupRelease(s.group);
    if (s.color_view) wgpuTextureViewRelease(s.color_view);
    if (s.out_view) wgpuTextureViewRelease(s.out_view);
    if (s.color) wgpuTextureRelease(s.color);
    if (s.out) wgpuTextureRelease(s.out);
    s = {};
}

// Gives everything back; the makers' work on the chip is waited for.
void up_forget() {
    if (g_up_pending.slot < 0 && !g_up_w && !g_up_slots[0].color && !g_up_slots[1].color) return;
    post::drain();
    if (g_upscaler_rest) g_upscaler_rest();
    g_up_pending = {};
    for (UpSlot &s : g_up_slots) up_drop(s);
    if (g_up_depth_view) wgpuTextureViewRelease(g_up_depth_view);
    if (g_up_motion_view) wgpuTextureViewRelease(g_up_motion_view);
    if (g_up_depth) wgpuTextureRelease(g_up_depth);
    if (g_up_motion) wgpuTextureRelease(g_up_motion);
    g_up_depth = g_up_motion = nullptr;
    g_up_depth_view = g_up_motion_view = nullptr;
    g_up_w = g_up_h = 0;
}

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

// draw() asks for every shape while the scene is drawn to the side. Flat pictures (the HUD, copies of the screen) stay where they are.
[[gnu::noinline]] void up_shift(const std::uint32_t *setup, std::uint32_t flags, int &ofx, int &ofy) {
    if (setup[1] != g_up_home) {
        if (g_up_done && (flags & 2u) && setup[12] == g_up_home) {
            g_up_done = false;
            g_up_shown = {setup[1], g_up_scene};
        }
        return;
    }
    if (g_up_done || setup[2] != g_up_fbw) return;
    const bool deep = (flags & 512u) && ((setup[7] >> 8) & 3u) >= 2u;  // tested against the depth of the scene
    if (!deep && ((flags & 2u) == 0 || (flags & 16u))) return;
    ofx -= g_up_side[0];
    ofy -= g_up_side[1];
}

// The size of the picture on the window (PS2_UPSCALE_SIZE=3840x2160 for a run without one).
void up_size(std::uint32_t &w, std::uint32_t &h) {
    const float aspect = g_options.widescreen ? 16.0f / 9.0f : 4.0f / 3.0f;
    if (g_surface && g_surface_width && g_surface_height) {
        const float vw = std::min(static_cast<float>(g_surface_width), static_cast<float>(g_surface_height) * aspect);
        w = static_cast<std::uint32_t>(std::lround(vw)), h = static_cast<std::uint32_t>(std::lround(vw / aspect));
        return;
    }
    static const std::string size = os::env("PS2_UPSCALE_SIZE");
    if (std::sscanf(size.c_str(), "%ux%u", &w, &h) != 2) w = 1920, h = 1080;
}

// Part of effects(): the scene of a picture is complete. `row`: its setup.
void up_scene(FxJob &f, const std::uint32_t *row, bool other_view, bool whole) {
    constexpr float kNear = 40.0f;  // what counts as nearest, in the game's units (a man is about 180)
    static std::uint64_t split_seen = 0;
    if (other_view || !whole) split_seen = frame_count() + 1;
    g_up_split = split_seen && frame_count() + 1 - split_seen < 30;
    f.up = up_kind(f.on);
    f.v[28][2] = f.on[E::kEdges] == 1 || (f.on[E::kEdges] == 2 && !f.up) ? 1.0f : 0.0f;  // the quick smoothing (fx.wgsl, finish)
    const bool lately = g_up_serial && frame_count() - g_up_serial <= 8;
    if (f.up) {
        f.scene = ++g_up_scene;
        const bool moved = g_up_moving && lately && !g_up_done && row[1] == g_up_home && row[2] == g_up_fbw;
        f.shift[0] = moved ? static_cast<float>(g_up_side[0]) / 16.0f * static_cast<float>(g_scale) : 0.0f;
        f.shift[1] = moved ? static_cast<float>(g_up_side[1]) / 16.0f * static_cast<float>(g_scale) : 0.0f;
        f.fresh = !lately || !f.moved_on;
        f.v[45][0] = f.shift[0], f.v[45][1] = f.shift[1], f.v[45][2] = f.fresh ? 1.0f : 0.0f;
        f.v[46][0] = kNear * f.v[10][2];
        g_up_home = row[1], g_up_fbw = row[2];
        g_up_serial = frame_count();
        g_up_moving = true;
        up_next_side();
    } else {
        g_up_moving = false;
        g_up_home = ~0u;
    }
    g_up_done = true;
    f.people = std::make_shared<PeopleWork>();
    PeopleWork &p = *f.people;
    std::memcpy(p.to_world, f.v[0], sizeof p.to_world);
    std::memcpy(p.was, f.v[4], sizeof p.was);
    std::copy_n(f.v[11], 3, p.eye);
    p.A = f.v[10][0], p.B = f.v[10][1];
    p.caster_z = g_people_caster_z;
    p.moves_wanted = f.up && !f.fresh;
    people_done(p, f.up != 0);
    p.start();
    static const bool log = !os::env("PS2_FX_LOG").empty();
    static std::uint32_t logged = 0;
    if (f.up && log && logged++ % 120 == 0) {
        p.pieces.wait();
        std::fprintf(stderr, "[upscaler] kind %d, home %X, shown at %X, to the side %.2f %.2f, %zu people's triangles, %zu found again%s\n", f.up, row[1], g_up_shown.fbp, f.shift[0], f.shift[1],
                     p.now->count, p.moves() / 9, f.fresh ? ", a new scene" : "");
    }
}

// ---- the work on the chip

WGPUTexture up_texture(std::uint32_t w, std::uint32_t h, WGPUTextureFormat format, WGPUTextureUsage usage, WGPUTextureView &view) {
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.size = {w, h, 1};
    td.format = format;
    td.usage = usage;
    const WGPUTexture t = wgpuDeviceCreateTexture(g_device, &td);
    view = wgpuTextureCreateView(t, nullptr);
    return t;
}

// The library must have seen a picture of the upscaler's filled, and read last: then it leaves it as the upscaler expects it, and never
// clears it. Submits `enc`.
void up_read_once(WGPUCommandEncoder enc, WGPUTextureView v) {
    const WGPUComputePassEncoder cp = wgpuCommandEncoderBeginComputePass(enc, nullptr);
    const WGPUBindGroup g = fx_group(0, {.t0 = v}, nullptr);
    wgpuComputePassEncoderSetPipeline(cp, g_fx_pipelines[kFxFinish]);
    wgpuComputePassEncoderSetBindGroup(cp, 0, g, 0, nullptr);
    wgpuComputePassEncoderDispatchWorkgroups(cp, 1, 1, 1);
    wgpuComputePassEncoderEnd(cp);
    wgpuComputePassEncoderRelease(cp);
    const WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, nullptr);
    wgpuQueueSubmit(g_queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);
    wgpuBindGroupRelease(g);
}

// (test aid) The picture as it came out, before the HUD.
void up_shot(const UpSlot &s, const std::string &path) {
    const std::uint32_t row = (s.out_w * 4 + 255) & ~255u;
    const std::uint64_t bytes = static_cast<std::uint64_t>(row) * s.out_h;
    const WGPUBuffer to = make_buffer(bytes, WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst);
    const WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g_device, nullptr);
    WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    from.texture = s.out;
    WGPUTexelCopyBufferInfo b = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    b.buffer = to;
    b.layout.bytesPerRow = row;
    b.layout.rowsPerImage = s.out_h;
    const WGPUExtent3D size{s.out_w, s.out_h, 1};
    wgpuCommandEncoderCopyTextureToBuffer(enc, &from, &b, &size);
    up_read_once(enc, s.out_view);
    bool done = false;
    WGPUBufferMapCallbackInfo cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.callback = [](WGPUMapAsyncStatus, WGPUStringView, void *flag, void *) { *static_cast<bool *>(flag) = true; };
    cb.userdata1 = &done;
    wgpuBufferMapAsync(to, WGPUMapMode_Read, 0, bytes, cb);
    wait_until(done);
    const auto *p = static_cast<const std::uint8_t *>(wgpuBufferGetConstMappedRange(to, 0, bytes));
    if (std::FILE *f = p ? os::open(path, "wb") : nullptr) {
        std::fprintf(f, "P6\n%u %u\n255\n", s.out_w, s.out_h);
        std::vector<std::uint8_t> line(s.out_w * 3u);
        for (std::uint32_t y = 0; y < s.out_h; ++y) {
            for (std::uint32_t x = 0; x < s.out_w; ++x) std::memcpy(&line[x * 3u], p + y * row + x * 4u, 3);
            std::fwrite(line.data(), 1, line.size(), f);
        }
        std::fclose(f);
    }
    wgpuBufferUnmap(to);
    wgpuBufferRelease(to);
}

// The textures for a picture of w x h. (All of one size: another size begins from nothing.)
UpSlot &up_ready(std::uint32_t scene, std::uint32_t w, std::uint32_t h) {
    std::uint32_t out_w = 0, out_h = 0;
    up_size(out_w, out_h);
    out_w = std::clamp(out_w, w, 7680u), out_h = std::clamp(out_h, h, 4320u);  // (they only make larger)
    UpSlot *s = &g_up_slots[scene & 1u];
    if (g_up_w != w || g_up_h != h || (s->out && (s->out_w != out_w || s->out_h != out_h))) {
        up_forget();
        g_up_w = w, g_up_h = h;
        g_up_depth = up_texture(w, h, WGPUTextureFormat_R32Float, WGPUTextureUsage_StorageBinding, g_up_depth_view);
        g_up_motion = up_texture(w, h, WGPUTextureFormat_RGBA16Float, WGPUTextureUsage_StorageBinding, g_up_motion_view);
    }
    if (!s->out) {
        s->w = w, s->h = h, s->out_w = out_w, s->out_h = out_h;
        s->color = up_texture(w, h, WGPUTextureFormat_RGBA8Unorm, kFxBoth, s->color_view);
        s->out = up_texture(out_w, out_h, WGPUTextureFormat_RGBA8Unorm, kFxBoth | WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc, s->out_view);
        const WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(g_device, nullptr);
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = s->out_view;
        color.loadOp = WGPULoadOp_Clear;
        color.storeOp = WGPUStoreOp_Store;
        WGPURenderPassDescriptor rd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        rd.colorAttachmentCount = 1;
        rd.colorAttachments = &color;
        const WGPURenderPassEncoder rp = wgpuCommandEncoderBeginRenderPass(enc, &rd);
        wgpuRenderPassEncoderEnd(rp);
        wgpuRenderPassEncoderRelease(rp);
        up_read_once(enc, s->out_view);
    }
    s->scene = scene;
    return *s;
}

// Part of encode_fx: where the scene, its depths and its motion go for FSR and DLSS.
UpSlotViews up_views(const FxJob &f) {
    UpSlot &s = up_ready(f.scene, f.width, f.height);
    s.good = false;
    s.frame = frame_count();
    s.sharpen = f.v[26][3], s.grain = f.v[28][0];
    g_up_pending = {static_cast<int>(&s - g_up_slots), f.up, {f.shift[0], f.shift[1]}, f.v[46][0] / f.v[10][2], f.fov, f.fresh, ps2::between::behind() > 0};
    return {s.color_view, g_up_depth_view, g_up_motion_view};
}

// Between the frame's work and the present pass: the upscaler puts its own work on the queue.
std::atomic<int> g_up_proven{0};  // the kind that has worked at least once
void up_do(const UpPending &p) {
    const pace_log::Span span(pace_log::kUpscaler);
#ifdef _WIN32
    UpSlot &s = g_up_slots[p.slot];
    SwceUpscale u{};
    u.color = wgpuTextureGetD3D12Resource(s.color), u.depth = wgpuTextureGetD3D12Resource(g_up_depth);
    u.motion = wgpuTextureGetD3D12Resource(g_up_motion), u.out = wgpuTextureGetD3D12Resource(s.out);
    u.width = s.w, u.height = s.h, u.out_width = s.out_w, u.out_height = s.out_h;
    u.jitter_x = p.shift[0], u.jitter_y = p.shift[1];
    u.near_plane = p.near_plane, u.fov_y = p.fov;
    u.frame_ms = 1000.0f / 59.94f / ps2::between::pictures();
    u.reset = p.reset;
    s.good = u.color && u.depth && u.motion && u.out && g_upscaler_run(p.kind, &u);
    g_up_proven = s.good ? p.kind : 0;
    static bool said = false;
    if (!s.good && !said) {
        said = true;
        std::fprintf(stderr, "[upscaler] %s\n", g_upscaler_text(p.kind));
        ps2::effects::set_upscalers(ps2::effects::upscalers() & ~(1u << p.kind));  // from the next picture on without it
    }
    // PS2_UPSCALE_SHOT=<folder>, every PS2_UPSCALE_EVERY pictures (test aid): what came out, before the HUD
    static const std::string shots = os::env("PS2_UPSCALE_SHOT");
    static const int every = std::max(1, std::atoi(os::env("PS2_UPSCALE_EVERY").c_str())), from = std::atoi(os::env("PS2_UPSCALE_FROM").c_str());
    if (!shots.empty() && s.good && frame_count() >= static_cast<unsigned>(from) && frame_count() % static_cast<unsigned>(every) == 0) {
        up_shot(s, shots + "/up_" + std::to_string(frame_count()) + (p.behind ? "_b" : "") + ".ppm");
    }
#endif
}

void up_run() {
    if (g_up_pending.slot < 0) return;
    const UpPending p = g_up_pending;
    g_up_pending = {};
    up_do(p);
}

// The same on the submit thread (gpu.cpp, post): once it is known to work, the picture on the window can be put together before it has run.
bool up_can_wait() {
    static const bool shots = !os::env("PS2_UPSCALE_SHOT").empty();
    return !shots && g_up_pending.kind == g_up_proven;
}
std::function<void()> up_later() {
    const UpPending p = g_up_pending;
    g_up_pending = {};
    g_up_slots[p.slot].good = true;
    return [p] { up_do(p); };
}

// ---- onto the window

constexpr const char *kUpShader = R"(
struct Up {
    shown: vec2<f32>,   // samples of the game's picture on the window
    all: vec2<f32>,     // samples it has
    halved: u32,        // the console sent every line twice
    sharpen: f32,
    grain: f32,
    time: f32,
}
@group(0) @binding(2) var up_t: texture_2d<f32>;    // the scene, by FSR or DLSS
@group(0) @binding(3) var base_t: texture_2d<f32>;  // the scene as it went in
@group(0) @binding(4) var up_s: sampler;
@group(0) @binding(5) var<uniform> up: Up;

// What the game has drawn on the scene since: its picture now against the scene as it was.
fn on_top(p: vec2<i32>) -> vec3<f32> {
    let q = clamp(p, vec2<i32>(0), vec2<i32>(up.shown) - 1);
    let now = unpack4x8unorm(pixels[blit.current + u32(q.y) * (1u + up.halved) * blit.width + u32(q.x)]).rgb;
    return now - textureLoad(base_t, q, 0).rgb;
}

fn up_at(uv: vec2<f32>) -> vec3<f32> { return textureSampleLevel(up_t, up_s, uv, 0.0).rgb; }

@fragment
fn fs_up(in: VertexOut) -> @location(0) vec4<f32> {
    let uv = in.uv * up.shown / up.all;
    let size = vec2<f32>(textureDimensions(up_t));
    let step = 1.0 / vec2<f32>(f32(blit.out_width), f32(blit.out_height)) * up.shown / up.all;
    var c = up_at(uv);
    if (any(step * size > vec2<f32>(1.02))) {  // a window smaller than the picture
        let d = step * 0.25;
        c = (up_at(uv - d) + up_at(uv + d) + up_at(uv + vec2<f32>(d.x, -d.y)) + up_at(uv + vec2<f32>(-d.x, d.y))) * 0.25;
    }
    if (up.sharpen > 0.0) {
        let n = up_at(uv - vec2<f32>(0.0, step.y));
        let s = up_at(uv + vec2<f32>(0.0, step.y));
        let w = up_at(uv - vec2<f32>(step.x, 0.0));
        let e = up_at(uv + vec2<f32>(step.x, 0.0));
        let low = min(min(min(n, s), min(w, e)), c);
        let high = max(max(max(n, s), max(w, e)), c);
        let k = -sqrt(clamp(min(low, 1.0 - high) / max(high, vec3<f32>(1e-3)), vec3<f32>(0.0), vec3<f32>(1.0))) * up.sharpen;
        c = clamp((c + (n + s + w + e) * k) / (1.0 + 4.0 * k), vec3<f32>(0.0), vec3<f32>(1.0));
    }
    if (up.grain > 0.0) {
        let cell = floor(in.uv * vec2<f32>(1280.0, 720.0));
        let g = fract(sin(dot(cell, vec2<f32>(12.9898, 78.233)) + up.time * 1.7) * 43758.5453) - 0.5;
        c = clamp(c + g * up.grain * (1.0 - dot(c, vec3<f32>(0.299, 0.587, 0.114)) * 0.6), vec3<f32>(0.0), vec3<f32>(1.0));
    }
    let p = in.uv * up.shown - 0.5;
    let o = floor(p);
    let t = p - o;
    let i = vec2<i32>(o);
    let a = on_top(i);
    let b = on_top(i + vec2<i32>(1, 0));
    let d = on_top(i + vec2<i32>(0, 1));
    let e = on_top(i + vec2<i32>(1, 1));
    let m = max(max(abs(a), abs(b)), max(abs(d), abs(e)));
    let much = max(m.r, max(m.g, m.b));
    if (much == 0.0) {
        return vec4<f32>(c, 1.0);
    }
    // A breath of change goes on top of the fine picture; where the game drew something of its own, its own picture shows.
    let mixed = clamp(c + mix(mix(a, b, t.x), mix(d, e, t.x), t.y), vec3<f32>(0.0), vec3<f32>(1.0));
    return vec4<f32>(mix(mixed, plain_look(in).rgb, smoothstep(0.02, 0.09, much)), 1.0);
}
)";

bool up_make_blit() {
    static bool failed = false;
    if (g_up_blit || failed) return g_up_blit != nullptr;
    failed = true;
    std::string text = kBlitShader;
    const std::string entry = "@fragment\nfn fs(in: VertexOut) -> @location(0) vec4<f32> {";
    for (std::size_t at; (at = text.find("\r\n")) != std::string::npos;) text.erase(at, 1);
    const std::size_t at = text.find(entry);
    if (at == std::string::npos) return false;
    text.replace(at, entry.size(), "fn plain_look(in: VertexOut) -> vec4<f32> {");
    text += kUpShader;
    WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
    source.code = WGPUStringView{text.data(), text.size()};
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &source.chain;
    const WGPUShaderModule module = wgpuDeviceCreateShaderModule(g_device, &md);
    WGPUBindGroupLayoutEntry e[6] = {};
    for (std::uint32_t i = 0; i < 6; ++i) {
        e[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        e[i].binding = i;
        e[i].visibility = WGPUShaderStage_Fragment;
    }
    e[0].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
    e[1].buffer.type = e[5].buffer.type = WGPUBufferBindingType_Uniform;
    e[2].texture.sampleType = e[3].texture.sampleType = WGPUTextureSampleType_Float;
    e[2].texture.viewDimension = e[3].texture.viewDimension = WGPUTextureViewDimension_2D;
    e[4].sampler.type = WGPUSamplerBindingType_Filtering;
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = 6;
    ld.entries = e;
    g_up_layout = wgpuDeviceCreateBindGroupLayout(g_device, &ld);
    WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pld.bindGroupLayoutCount = 1;
    pld.bindGroupLayouts = &g_up_layout;
    const WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(g_device, &pld);
    WGPUColorTargetState color = WGPU_COLOR_TARGET_STATE_INIT;
    color.format = g_surface_format;
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = module;
    fragment.entryPoint = view("fs_up");
    fragment.targetCount = 1;
    fragment.targets = &color;
    WGPURenderPipelineDescriptor rd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    rd.layout = layout;
    rd.vertex.module = module;
    rd.vertex.entryPoint = view("vs");
    rd.fragment = &fragment;
    g_up_blit = wgpuDeviceCreateRenderPipeline(g_device, &rd);
    g_up_params = make_buffer(32, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
    wgpuShaderModuleRelease(module);
    wgpuPipelineLayoutRelease(layout);
    return g_up_blit != nullptr;
}

// For encode_present: the bind group when the picture that is shown has an upscaled scene, else null.
WGPUBindGroup up_present() {
    const DisplaySource &src = g_last_src;
    if (!g_up_w || src.dbx || src.dby || src.overlay.active || (src.psm != 0 && src.psm != 1) || post::g_blit[4]) return nullptr;
    for (UpSlot &s : g_up_slots) {
        if (!s.good || s.scene != g_up_shown.scene || src.fbp != g_up_shown.fbp || frame_count() - s.frame > 8) continue;
        const std::uint32_t rows = src.halved ? (src.height + 1) / 2 : src.height;
        if (src.width * g_scale > s.w || rows * g_scale > s.h || !up_make_blit()) return nullptr;
        struct {
            float shown[2], all[2];
            std::uint32_t halved;
            float sharpen, grain, time;
        } u{{static_cast<float>(src.width * g_scale), static_cast<float>(rows * g_scale)}, {static_cast<float>(s.w), static_cast<float>(s.h)}, src.halved ? 1u : 0u, s.sharpen, s.grain, static_cast<float>(frame_count() & 1023u)};
        wgpuQueueWriteBuffer(g_queue, g_up_params, 0, &u, sizeof u);
        if (!s.group) {
            WGPUBindGroupEntry e[6] = {};
            for (std::uint32_t i = 0; i < 6; ++i) {
                e[i] = WGPU_BIND_GROUP_ENTRY_INIT;
                e[i].binding = i;
            }
            e[0].buffer = g_scratch, e[0].size = WGPU_WHOLE_SIZE;
            e[1].buffer = g_blit_params, e[1].size = 32;
            e[2].textureView = s.out_view;
            e[3].textureView = s.color_view;
            e[4].sampler = g_fx_smooth;
            e[5].buffer = g_up_params, e[5].size = 32;
            WGPUBindGroupDescriptor bd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
            bd.layout = g_up_layout;
            bd.entryCount = 6;
            bd.entries = e;
            s.group = wgpuDeviceCreateBindGroup(g_device, &bd);
        }
        return s.group;
    }
    return nullptr;
}
