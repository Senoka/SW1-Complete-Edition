// Part of gpu.cpp: the effects of the second GRAPHICS page (fx.wgsl), put on a battle's picture when the map, the people and the
// sparks are drawn and the HUD is not: where the marker of effects.cpp stands in the drawing. effects() turns the marker into a
// command of the frame's work; encode_fx() carries it out: frame and z buffer out of the emulated memory into textures, the effects
// from texture to texture, and the frame back.
//
// Nothing here runs, and no graphics memory is taken, while every effect is off.

namespace E = ps2::effects;
#include "metal.inl"

constexpr std::uint32_t kFxWords = 48, kFxSlots = 4, kFxSlotBytes = kFxWords * 16;
struct FxRaw {  // what the numbers of a picture's effects are made from: once for each of its pictures (tape.inl)
    std::uint32_t words[E::kWords] = {}, row[kSetupWords] = {};
    std::uint32_t x0 = 0, x1 = 0, y0 = 0, y1 = 0, fog = 0, caster_z = ~0u, camera = 0;  // (camera: which of the picture's)
    double left = 0, top = 0;
    E::Values on{};
    std::shared_ptr<People> people;
    bool taa = false, moved = false, lately = false;  // taa.inl; it was drawn to the side; there was a scene just before
    std::uint32_t width() const { return row[2] * 64u * g_scale; }
    std::uint32_t height() const { return (y1 < 224 ? 224u : 512u) * g_scale; }
};
struct FxJob {
    std::shared_ptr<FxRaw> raw;        // of a tape: the rest is made anew for each picture
    bool skip = false;                 // there is no camera to go by
    float v[kFxWords][4] = {};  // fx.wgsl's f()
    std::uint32_t width = 0, height = 0, right = 0, bottom = 0;  // the frame, and where the view's box ends, in samples
    std::uint32_t shadow_size = 0;       // a cascade's side
    std::shared_ptr<PeopleWork> people;  // what the helpers make of the people's triangles (people.inl)
    E::Values on{};
    std::uint32_t walls = 0;           // no effects but the map of the scenery (hidden.inl): the picture's number
    bool taa = false, moved_on = false;  // taa.inl; the camera's movement since the picture before is known
};
std::vector<FxJob> g_fx_jobs;  // of the submit being built
std::uint32_t g_fx_index = 0;  // those carried out in this submit

enum FxPass { kFxFetch, kFxPut, kFxPrep, kFxSmoothA, kFxSmoothB, kFxShade, kFxBlurX, kFxBlurY, kFxLight, kFxSkin, kFxShafts, kFxMotion, kFxBlurDown, kFxBlurDisc, kFxBlurMix, kFxGlowFirst, kFxGlowDown, kFxGlowUp, kFxGrade, kFxFinish, kFxVectors, kFxSteady, kFxWalls, kFxPasses };
constexpr const char *kFxEntries[kFxPasses] = {"fetch", "put", "prep", "smooth_a", "smooth_b", "shade", "blur_x", "blur_y", "light", "skin", "shafts", "motion", "blur_down", "blur_disc", "blur_mix", "glow_first", "glow_down", "glow_up", "grade", "finish", "vectors", "steady", "walls"};
constexpr std::uint32_t kGlowLevels = 6;
enum FxTexture { kTexDummy, kTexDummyDepth, kTexDummy16, kTexDummy8, kTexDummy32, kTexFrame, kTexDist, kTexA, kTexB, kTexC, kTexD, kTexNormals, kTexNormals2, kTexShade, kTexShade2, kTexBeams, kTexBeams2, kTexSoft, kTexSoft2, kTexShadow, kTexMoves, kTexMovesDepth, kTexVectors, kTexPast, kTexPast2, kTexWalls, kTexGlow, kTexGlowUp = kTexGlow + kGlowLevels, kFxTextures = kTexGlowUp + kGlowLevels };
struct FxTex {
    WGPUTexture texture = nullptr;
    WGPUTextureView view = nullptr;
    std::uint32_t w = 0, h = 0;
};
FxTex g_fx_tex[kFxTextures];
WGPUBindGroupLayout g_fx_layout = nullptr, g_fx_memory_layout = nullptr;
WGPUComputePipeline g_fx_pipelines[kFxPasses] = {};
WGPURenderPipeline g_fx_shadow = nullptr, g_fx_cover = nullptr, g_fx_moves = nullptr;
WGPUBuffer g_fx_params = nullptr, g_fx_casters = nullptr, g_fx_moved = nullptr;
std::uint64_t g_fx_casters_size = 0, g_fx_moved_size = 0;
WGPUSampler g_fx_smooth = nullptr, g_fx_compare = nullptr;
std::uint32_t g_fx_idle = 0;     // presents since an effect was last used
std::atomic<int> g_fx_state{0};  // 0 not tried, 1 ready, 2 on the way, -1 not possible on this card

// A texture of a size; made anew when that changes. The one before is let go first (graphics memory).
WGPUTextureView fx_texture(int which, std::uint32_t w, std::uint32_t h, WGPUTextureFormat format, WGPUTextureUsage usage) {
    FxTex &t = g_fx_tex[which];
    if (t.view && t.w == w && t.h == h) return t.view;
    if (t.view) wgpuTextureViewRelease(t.view);
    if (t.texture) wgpuTextureRelease(t.texture);
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.size = {w, h, 1};
    td.format = format;
    td.usage = usage;
    t.texture = wgpuDeviceCreateTexture(g_device, &td);
    t.view = wgpuTextureCreateView(t.texture, nullptr);
    t.w = w;
    t.h = h;
    return t.view;
}
constexpr WGPUTextureUsage kFxBoth = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding;
WGPUTextureView fx_float(int which, std::uint32_t w, std::uint32_t h) { return fx_texture(which, w, h, WGPUTextureFormat_RGBA16Float, kFxBoth | WGPUTextureUsage_RenderAttachment); }
WGPUTextureView fx_bytes(int which, std::uint32_t w, std::uint32_t h) { return fx_texture(which, w, h, WGPUTextureFormat_RGBA8Unorm, kFxBoth); }

void fx_exact(std::uint32_t samples) {  // the draw program's own depths (gs.wgsl, exact); 0: a stand-in that is never written
    if (g_exact_depths && g_exact_samples == samples) return;
    if (g_exact_depths) wgpuBufferRelease(g_exact_depths);
    g_exact_depths = make_buffer(std::max<std::uint64_t>(samples, 4) * 4, WGPUBufferUsage_Storage);
    g_exact_samples = samples;
    if (g_group) rebuild_group();
}

// Once a picture. The effects have been off for a while: what they keep is given back.
void fx_rest() {
    if (g_fx_state != 1 || ++g_fx_idle != 300) return;
    for (int i = kTexFrame; i < kFxTextures; ++i) {
        FxTex &t = g_fx_tex[i];
        if (t.view) wgpuTextureViewRelease(t.view);
        if (t.texture) wgpuTextureRelease(t.texture);
        t = {};
    }
    if (g_fx_casters) wgpuBufferRelease(g_fx_casters);
    g_fx_casters = nullptr;
    g_fx_casters_size = 0;
    g_fx_row = 0;
    fx_exact(0);
}

bool fx_make() {
    const std::uint32_t errors = g_errors;
    const auto began = std::chrono::steady_clock::now();
    constexpr std::uint32_t kBindings = 11;
    WGPUBindGroupLayoutEntry e[kBindings] = {};
    for (std::uint32_t i = 0; i < kBindings; ++i) {
        e[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        e[i].binding = i;
        e[i].visibility = WGPUShaderStage_Compute;
        if (i >= 2 && i <= 6) e[i].texture.viewDimension = WGPUTextureViewDimension_2D;
    }
    e[0].visibility = WGPUShaderStage_Compute | WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
    e[0].buffer.type = WGPUBufferBindingType_Uniform;
    e[1].sampler.type = WGPUSamplerBindingType_Filtering;
    e[2].texture.sampleType = e[3].texture.sampleType = e[4].texture.sampleType = WGPUTextureSampleType_Float;
    e[5].texture.sampleType = WGPUTextureSampleType_UnfilterableFloat;
    e[5].visibility = WGPUShaderStage_Compute | WGPUShaderStage_Fragment;
    e[6].texture.sampleType = WGPUTextureSampleType_Depth;
    e[7].sampler.type = WGPUSamplerBindingType_Comparison;
    const WGPUTextureFormat formats[3] = {WGPUTextureFormat_RGBA16Float, WGPUTextureFormat_RGBA8Unorm, WGPUTextureFormat_R32Float};
    for (int i = 0; i < 3; ++i) {
        e[8 + i].storageTexture.access = WGPUStorageTextureAccess_WriteOnly;
        e[8 + i].storageTexture.format = formats[i];
        e[8 + i].storageTexture.viewDimension = WGPUTextureViewDimension_2D;
    }
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = kBindings;
    ld.entries = e;
    g_fx_layout = wgpuDeviceCreateBindGroupLayout(g_device, &ld);
    WGPUBindGroupLayoutEntry m[4] = {};
    for (std::uint32_t i = 0; i < 4; ++i) {
        m[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        m[i].binding = i;
        m[i].visibility = i == 3 ? WGPUShaderStage_Vertex : WGPUShaderStage_Compute;
        m[i].buffer.type = i == 1 || i == 3 ? WGPUBufferBindingType_ReadOnlyStorage : WGPUBufferBindingType_Storage;
    }
    ld.entryCount = 4;
    ld.entries = m;
    g_fx_memory_layout = wgpuDeviceCreateBindGroupLayout(g_device, &ld);
    const WGPUBindGroupLayout both[2] = {g_fx_layout, g_fx_memory_layout};
    WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pld.bindGroupLayouts = both;
    pld.bindGroupLayoutCount = 1;
    const WGPUPipelineLayout one_layout = wgpuDeviceCreatePipelineLayout(g_device, &pld);
    pld.bindGroupLayoutCount = 2;
    const WGPUPipelineLayout two_layout = wgpuDeviceCreatePipelineLayout(g_device, &pld);

    std::string text;  // PS2_FX_SHADER=<file>: this WGSL text instead (test aid)
    if (const std::string path = os::env("PS2_FX_SHADER"); !path.empty()) {
        if (std::FILE *file = os::open(path.c_str(), "rb")) {
            char buffer[65536];
            for (std::size_t n; (n = std::fread(buffer, 1, sizeof buffer, file)) > 0;) text.append(buffer, n);
            std::fclose(file);
        }
    }
    WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
    source.code = text.empty() ? view(kFxShader) : WGPUStringView{text.data(), text.size()};
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &source.chain;
    const WGPUShaderModule module = wgpuDeviceCreateShaderModule(g_device, &md);
    if (!module) return false;
    at_once(kFxPasses, [&](int i) {
        WGPUComputePipelineDescriptor cd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
        cd.layout = i <= kFxPut || i == kFxWalls ? two_layout : one_layout;
        cd.compute.module = module;
        cd.compute.entryPoint = view(kFxEntries[i]);
        g_fx_pipelines[i] = wgpuDeviceCreateComputePipeline(g_device, &cd);
    });
    if (!std::all_of(std::begin(g_fx_pipelines), std::end(g_fx_pipelines), [](const auto &p) { return p != nullptr; })) return false;
    WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
    depth.format = WGPUTextureFormat_Depth32Float;
    depth.depthWriteEnabled = WGPUOptionalBool_True;
    depth.depthCompare = WGPUCompareFunction_Less;
    WGPURenderPipelineDescriptor rd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    rd.layout = two_layout;
    rd.vertex.module = module;
    rd.vertex.entryPoint = view("vs_shadow");
    rd.depthStencil = &depth;
    g_fx_shadow = wgpuDeviceCreateRenderPipeline(g_device, &rd);
    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.operation = blend.alpha.operation = WGPUBlendOperation_Add;
    blend.color.srcFactor = WGPUBlendFactor_One;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;  // (an added light has alpha 0)
    blend.alpha.srcFactor = WGPUBlendFactor_Zero;
    blend.alpha.dstFactor = WGPUBlendFactor_One;
    WGPUColorTargetState color = WGPU_COLOR_TARGET_STATE_INIT;
    color.format = WGPUTextureFormat_RGBA16Float;
    color.blend = &blend;
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = module;
    fragment.entryPoint = view("fs_weather");
    fragment.targetCount = 1;
    fragment.targets = &color;
    rd.layout = one_layout;
    rd.vertex.entryPoint = view("vs_weather");
    rd.depthStencil = nullptr;
    rd.fragment = &fragment;
    g_fx_cover = wgpuDeviceCreateRenderPipeline(g_device, &rd);
    color.blend = nullptr;
    fragment.entryPoint = view("fs_moves");
    rd.layout = two_layout;
    rd.vertex.entryPoint = view("vs_moves");
    depth.depthCompare = WGPUCompareFunction_Greater;
    rd.depthStencil = &depth;
    g_fx_moves = wgpuDeviceCreateRenderPipeline(g_device, &rd);
    wgpuShaderModuleRelease(module);

    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.addressModeU = sd.addressModeV = sd.addressModeW = WGPUAddressMode_ClampToEdge;
    sd.magFilter = sd.minFilter = WGPUFilterMode_Linear;
    g_fx_smooth = wgpuDeviceCreateSampler(g_device, &sd);
    sd.compare = WGPUCompareFunction_LessEqual;
    g_fx_compare = wgpuDeviceCreateSampler(g_device, &sd);
    g_fx_params = make_buffer(kFxSlots * kFxSlotBytes, WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst);
    fx_texture(kTexDummy, 1, 1, WGPUTextureFormat_RGBA8Unorm, WGPUTextureUsage_TextureBinding);
    fx_texture(kTexDummyDepth, 1, 1, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_TextureBinding | WGPUTextureUsage_RenderAttachment);
    fx_texture(kTexDummy16, 1, 1, WGPUTextureFormat_RGBA16Float, kFxBoth);
    fx_texture(kTexDummy8, 1, 1, WGPUTextureFormat_RGBA8Unorm, kFxBoth);
    fx_texture(kTexDummy32, 1, 1, WGPUTextureFormat_R32Float, kFxBoth);
    if (!g_fx_shadow || !g_fx_cover || !g_fx_moves || !g_fx_params || g_errors != errors) return false;
    std::fprintf(stderr, "[gpu] effects made ready in %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count());
    return true;
}

// The programs are made at the start (init), beside the draw programs; fx_wait waits for them, so that nothing is left to make in a battle.
bool fx_ready() {
    if (g_fx_state == 0) {
        g_fx_state = 2;
        const auto work = [] {
            const bool made = fx_make();
            if (!made) std::fprintf(stderr, "[gpu] effects: not possible on this graphics card\n");
            g_fx_state = made ? 1 : -1;
        };
#ifdef __EMSCRIPTEN__
        work();
#else
        std::thread(work).detach();
#endif
    }
    return g_fx_state == 1;
}

void fx_wait() {
#ifndef __EMSCRIPTEN__
    while (g_fx_state == 2) std::this_thread::sleep_for(std::chrono::milliseconds(2));
#endif
}

// ---- Carrying it out

struct FxBind {
    WGPUTextureView t0 = nullptr, t1 = nullptr, t2 = nullptr, shadow = nullptr, out16 = nullptr, out8 = nullptr, out32 = nullptr;
};

WGPUBindGroup fx_group(std::uint32_t slot, const FxBind &b, WGPUTextureView dist) {
    const auto or_dummy = [](WGPUTextureView v, int which) { return v ? v : g_fx_tex[which].view; };
    WGPUBindGroupEntry e[11] = {};
    for (std::uint32_t i = 0; i < 11; ++i) {
        e[i] = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i].binding = i;
    }
    e[0].buffer = g_fx_params;
    e[0].offset = slot * kFxSlotBytes;
    e[0].size = kFxSlotBytes;
    e[1].sampler = g_fx_smooth;
    e[2].textureView = or_dummy(b.t0, kTexDummy);
    e[3].textureView = or_dummy(b.t1, kTexDummy);
    e[4].textureView = or_dummy(b.t2, kTexDummy);
    e[5].textureView = or_dummy(dist, kTexDummy);
    e[6].textureView = or_dummy(b.shadow, kTexDummyDepth);
    e[7].sampler = g_fx_compare;
    e[8].textureView = or_dummy(b.out16, kTexDummy16);
    e[9].textureView = or_dummy(b.out8, kTexDummy8);
    e[10].textureView = or_dummy(b.out32, kTexDummy32);
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = g_fx_layout;
    d.entryCount = 11;
    d.entries = e;
    return wgpuDeviceCreateBindGroup(g_device, &d);
}

// Between compute passes. `stamp`: two places of the profile's time stamps, or -1.
void encode_walls(WGPUCommandEncoder enc, const FxJob &f, std::uint32_t slot);
void encode_fx(WGPUCommandEncoder enc, FxJob &f, std::uint32_t index, int stamp = -1) {
    if (f.walls) return encode_walls(enc, f, index % kFxSlots);
    g_fx_idle = 0;
    const auto on = [&](E::Effect effect) { return f.on[effect] != 0; };
    const std::uint32_t W = f.width, H = f.height, slot = index % kFxSlots;
    wgpuQueueWriteBuffer(g_queue, g_fx_params, slot * kFxSlotBytes, f.v, sizeof f.v);
    std::vector<WGPUBindGroup> groups;
    WGPUTextureView dist = nullptr;
    const auto group = [&](const FxBind &b) {
        groups.push_back(fx_group(slot, b, dist));
        return groups.back();
    };
    WGPUPassTimestampWrites begin = WGPU_PASS_TIMESTAMP_WRITES_INIT, end = WGPU_PASS_TIMESTAMP_WRITES_INIT;
    begin.querySet = end.querySet = g_profile_queries;
    if (stamp >= 0) begin.beginningOfPassWriteIndex = static_cast<std::uint32_t>(stamp), end.endOfPassWriteIndex = static_cast<std::uint32_t>(stamp) + 1;

    // The people's triangles: two views of one submit each have a half of the buffer.
    if (f.people) {
        const pace_log::Span span(pace_log::kPeople);
        f.people->pieces.wait();
    }
    static std::uint64_t turn = 0;
    const std::uint64_t casters = f.people ? f.people->casters() : 0, bytes = casters * 4, half = turn++ & 1u;
    if (!g_fx_casters || bytes * 2 > g_fx_casters_size) {
        if (g_fx_casters) wgpuBufferRelease(g_fx_casters);
        g_fx_casters_size = std::max<std::uint64_t>((bytes * 3 + 0xFFFFFu) & ~0xFFFFFull, 2u << 20);
        g_fx_casters = make_buffer(g_fx_casters_size, WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
    }
    if (bytes) people_upload(g_fx_casters, half * (g_fx_casters_size / 2), *f.people, &PeopleWork::Part::casters);
    WGPUBuffer buffers[4] = {g_vram, g_tables, g_exact_depths, g_fx_casters};
    WGPUBindGroupEntry me[4] = {};
    for (std::uint32_t i = 0; i < 4; ++i) {
        me[i] = WGPU_BIND_GROUP_ENTRY_INIT;
        me[i].binding = i;
        me[i].buffer = buffers[i];
        me[i].size = WGPU_WHOLE_SIZE;
    }
    WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    gd.layout = g_fx_memory_layout;
    gd.entryCount = 4;
    gd.entries = me;
    const WGPUBindGroup memory = wgpuDeviceCreateBindGroup(g_device, &gd);
    groups.push_back(memory);

    const std::uint32_t cascades = static_cast<std::uint32_t>(f.v[22][0]);
    WGPUTextureView shadow_view = nullptr;
    if (f.shadow_size) {
        shadow_view = fx_texture(kTexShadow, f.shadow_size * cascades, f.shadow_size, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding);
        WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        depth.view = shadow_view;
        depth.depthLoadOp = WGPULoadOp_Clear;
        depth.depthStoreOp = WGPUStoreOp_Store;
        depth.depthClearValue = 1.0f;
        WGPURenderPassDescriptor rd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        rd.depthStencilAttachment = &depth;
        if (stamp >= 0) rd.timestampWrites = &begin;
        WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rd);
        wgpuRenderPassEncoderSetPipeline(pass, g_fx_shadow);
        wgpuRenderPassEncoderSetBindGroup(pass, 0, group({}), 0, nullptr);
        wgpuRenderPassEncoderSetBindGroup(pass, 1, memory, 0, nullptr);
        const std::uint32_t first = static_cast<std::uint32_t>(half * (g_fx_casters_size / 2) / 8), side = f.shadow_size;
        for (std::uint32_t c = 0; c < cascades && casters; ++c) {
            wgpuRenderPassEncoderSetViewport(pass, static_cast<float>(c * side), 0.0f, static_cast<float>(side), static_cast<float>(side), 0.0f, 1.0f);
            wgpuRenderPassEncoderSetScissorRect(pass, c * side, 0, side, side);
            wgpuRenderPassEncoderDraw(pass, static_cast<std::uint32_t>(casters / 2), 1, first, c);
        }
        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
    }

    WGPUComputePassEncoder pass = nullptr;
    const auto open = [&](const WGPUPassTimestampWrites *writes) {
        WGPUComputePassDescriptor cd = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
        cd.timestampWrites = writes;
        pass = wgpuCommandEncoderBeginComputePass(enc, &cd);
    };
    const auto close = [&] {
        wgpuComputePassEncoderEnd(pass);
        wgpuComputePassEncoderRelease(pass);
    };
    // Only the part of a texture the view is in; `dx`, `dy`: how many times smaller than the picture it is.
    const auto run = [&](FxPass p, const FxBind &b, std::uint32_t dx = 1, std::uint32_t dy = 1) {
        wgpuComputePassEncoderSetPipeline(pass, g_fx_pipelines[p]);
        wgpuComputePassEncoderSetBindGroup(pass, 0, group(b), 0, nullptr);
        if (p <= kFxPut) wgpuComputePassEncoderSetBindGroup(pass, 1, memory, 0, nullptr);
        wgpuComputePassEncoderDispatchWorkgroups(pass, (f.right / dx + 8) / 8, (f.bottom / dy + 8) / 8, 1);
    };
    open(stamp >= 0 && !f.shadow_size ? &begin : nullptr);
    WGPUTextureView now = fx_bytes(kTexFrame, W, H);
    {
        const WGPUTextureView to = fx_texture(kTexDist, W, H, WGPUTextureFormat_R32Float, kFxBoth);
        run(kFxFetch, {.out8 = now, .out32 = to});
        dist = to;
    }
    int spare = kTexA;
    const auto next = [&] {
        const WGPUTextureView v = fx_float(spare, W, H);
        spare = spare == kTexA ? kTexB : kTexA;
        return v;
    };
    const bool light = on(E::kShadows) || on(E::kLighting) || on(E::kShade) || on(E::kClouds) || on(E::kHaze) || on(E::kWet) || on(E::kMetal) || on(E::kSkin);
    const std::uint32_t hw = W / 2, hh = H / 2;
    WGPUTextureView shade_view = nullptr, normals = nullptr, beams = nullptr;
    if (f.v[33][2] > 0.0f) run(kFxPrep, {.out16 = normals = fx_float(kTexNormals, hw, hh)}, 2, 2);
    if (on(E::kShade)) {
        const WGPUTextureView a = fx_float(kTexShade, hw, hh), b = fx_float(kTexShade2, hw, hh);
        run(kFxShade, {.t1 = normals, .out16 = a}, 2, 2);
        run(kFxBlurX, {.t0 = a, .t1 = normals, .out16 = b}, 2, 2);
        run(kFxBlurY, {.t0 = b, .t1 = normals, .out16 = a}, 2, 2);
        shade_view = a;
    }
    if (on(E::kShafts)) {
        const WGPUTextureView a = fx_float(kTexBeams, hw, hh), b = fx_float(kTexBeams2, hw, hh);
        run(kFxShafts, {.out16 = a}, 2, 2);
        run(kFxBlurX, {.t0 = a, .t1 = normals, .out16 = b}, 2, 2);
        run(kFxBlurY, {.t0 = b, .t1 = normals, .out16 = a}, 2, 2);
        beams = a;
    }
    if (on(E::kLighting) || on(E::kMetal) || on(E::kSkin)) {
        const WGPUTextureView other = fx_float(kTexNormals2, hw, hh);
        run(kFxSmoothA, {.t0 = normals, .out16 = other}, 2, 2);
        run(kFxSmoothB, {.t0 = other, .out16 = normals}, 2, 2);
    }
    if (light || on(E::kWeather)) {
        const WGPUTextureView to = next();
        run(kFxLight, {.t0 = now, .t1 = shade_view, .t2 = normals, .shadow = shadow_view, .out16 = to});
        now = to;
    }
    if (f.on[E::kSkin] > 1) {
        const WGPUTextureView to = next();
        run(kFxSkin, {.t0 = now, .out16 = to});
        now = to;
    }
    if (f.v[26][0] > 0.0f) {
        const WGPUTextureView to = next();
        run(kFxMotion, {.t0 = now, .out16 = to});
        now = to;
    }
    if (on(E::kFocus)) {
        const WGPUTextureView a = fx_float(kTexSoft, hw, hh), b = fx_float(kTexSoft2, hw, hh), to = next();
        run(kFxBlurDown, {.t0 = now, .out16 = a}, 2, 2);
        run(kFxBlurDisc, {.t0 = a, .out16 = b}, 2, 2);
        run(kFxBlurMix, {.t0 = now, .t1 = b, .out16 = to});
        now = to;
    }
    if (on(E::kWeather)) {
        close();
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = now;
        color.loadOp = WGPULoadOp_Load;
        color.storeOp = WGPUStoreOp_Store;
        WGPURenderPassDescriptor rd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        rd.colorAttachmentCount = 1;
        rd.colorAttachments = &color;
        WGPURenderPassEncoder draw = wgpuCommandEncoderBeginRenderPass(enc, &rd);
        wgpuRenderPassEncoderSetPipeline(draw, g_fx_cover);
        wgpuRenderPassEncoderSetBindGroup(draw, 0, group({}), 0, nullptr);
        wgpuRenderPassEncoderDraw(draw, 6, static_cast<std::uint32_t>(f.v[42][1]), 0, 0);
        wgpuRenderPassEncoderEnd(draw);
        wgpuRenderPassEncoderRelease(draw);
        open(nullptr);
    }
    WGPUTextureView glow = nullptr;
    if (on(E::kGlow)) {
        // A quarter of the width and half the height to begin with: a sample is about twice as high as wide.
        WGPUTextureView level[kGlowLevels];
        std::uint32_t w = W / 4, h = hh, n = 0, dx = 4, dy = 2;
        for (; n < kGlowLevels && w >= 8 && h >= 8; ++n, w /= 2, h /= 2, dx *= 2, dy *= 2) {
            level[n] = fx_float(kTexGlow + static_cast<int>(n), w, h);
            run(n ? kFxGlowDown : kFxGlowFirst, {.t0 = n ? level[n - 1] : now, .out16 = level[n]}, dx, dy);
        }
        glow = n ? level[n - 1] : nullptr;
        for (std::uint32_t i = n; i-- > 1;) {
            const FxTex &size = g_fx_tex[kTexGlow + i - 1];
            const WGPUTextureView to = fx_float(kTexGlowUp + static_cast<int>(i) - 1, size.w, size.h);
            run(kFxGlowUp, {.t0 = glow, .t1 = level[i - 1], .out16 = to}, 4u << (i - 1), 2u << (i - 1));
            glow = to;
        }
    }
    WGPUTextureView done = now;
    const bool plain = f.taa && std::all_of(f.on.begin(), f.on.end(), [&](const int &v) { return !v || &v == &f.on[E::kEdges] || &v == &f.on[E::kSharpen] || &v == &f.on[E::kGrain]; });
    if (!plain) {
        done = fx_bytes(kTexC, W, H);
        run(kFxGrade, {.t0 = now, .t1 = glow, .t2 = beams, .out8 = done});
    }
    const auto steady = [&]() -> WGPUTextureView {
        const std::uint64_t moved = f.people ? f.people->moves() * 4 : 0;
        if (!g_fx_moved || moved > g_fx_moved_size) {
            if (g_fx_moved) wgpuBufferRelease(g_fx_moved);
            g_fx_moved_size = std::max<std::uint64_t>((moved * 3 / 2 + 0xFFFFFu) & ~0xFFFFFull, 2u << 20);
            g_fx_moved = make_buffer(g_fx_moved_size, WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
        }
        if (moved) people_upload(g_fx_moved, 0, *f.people, &PeopleWork::Part::moves);
        me[3].buffer = g_fx_moved;
        const WGPUBindGroup with_moves = wgpuDeviceCreateBindGroup(g_device, &gd);
        groups.push_back(with_moves);
        const WGPUTextureView moves = fx_float(kTexMoves, W, H);
        close();
        {
            WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
            color.view = moves;
            color.loadOp = WGPULoadOp_Clear;
            color.storeOp = WGPUStoreOp_Store;
            WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
            depth.view = fx_texture(kTexMovesDepth, W, H, WGPUTextureFormat_Depth32Float, WGPUTextureUsage_RenderAttachment);
            depth.depthLoadOp = WGPULoadOp_Clear;
            depth.depthStoreOp = WGPUStoreOp_Discard;
            depth.depthClearValue = 0.0f;
            WGPURenderPassDescriptor rd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
            rd.colorAttachmentCount = 1;
            rd.colorAttachments = &color;
            rd.depthStencilAttachment = &depth;
            WGPURenderPassEncoder draw = wgpuCommandEncoderBeginRenderPass(enc, &rd);
            if (moved) {
                wgpuRenderPassEncoderSetPipeline(draw, g_fx_moves);
                wgpuRenderPassEncoderSetBindGroup(draw, 0, group({}), 0, nullptr);
                wgpuRenderPassEncoderSetBindGroup(draw, 1, with_moves, 0, nullptr);
                wgpuRenderPassEncoderDraw(draw, static_cast<std::uint32_t>(moved / 12), 1, 0, 0);
            }
            wgpuRenderPassEncoderEnd(draw);
            wgpuRenderPassEncoderRelease(draw);
        }
        open(nullptr);
        static int past = 0;
        past ^= 1;
        const WGPUTextureView vectors = fx_float(kTexVectors, W, H), to = fx_float(kTexPast + past, W, H), from = fx_float(kTexPast + (past ^ 1), W, H);
        run(kFxVectors, {.t1 = moves, .out16 = vectors});
        run(kFxSteady, {.t0 = done, .t1 = from, .t2 = vectors, .out16 = to});
        return to;
    };
    if (f.taa) done = steady();
    if (f.v[28][2] > 0 || on(E::kSharpen) || on(E::kGrain)) {
        const WGPUTextureView to = fx_bytes(kTexD, W, H);
        run(kFxFinish, {.t0 = done, .out8 = to});
        done = to;
    }
    close();
    open(stamp >= 0 ? &end : nullptr);
    run(kFxPut, {.t0 = done});
    close();
    for (WGPUBindGroup g : groups) wgpuBindGroupRelease(g);
}

// ---- Making the command (the thread that draws)

bool fx_invert(const double m[16], double out[16]) {
    double a[4][8];
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 8; ++k) a[i][k] = k < 4 ? m[i * 4 + k] : k - 4 == i;
    for (int c = 0; c < 4; ++c) {
        int best = c;
        for (int i = c + 1; i < 4; ++i)
            if (std::fabs(a[i][c]) > std::fabs(a[best][c])) best = i;
        if (!(std::fabs(a[best][c]) > 1e-12)) return false;
        std::swap(a[c], a[best]);
        const double by = 1.0 / a[c][c];
        for (double &x : a[c]) x *= by;
        for (int i = 0; i < 4; ++i) {
            if (i == c) continue;
            const double k = a[i][c];
            for (int n = 0; n < 8; ++n) a[i][n] -= k * a[c][n];
        }
    }
    for (int i = 0; i < 4; ++i)
        for (int k = 0; k < 4; ++k) out[i * 4 + k] = a[i][k + 4];
    return true;
}

struct FxVec {
    double x, y, z;
};
double dot(const FxVec &a, const FxVec &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
FxVec cross(const FxVec &a, const FxVec &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
FxVec unit(const FxVec &a) {
    const double n = std::sqrt(dot(a, a));
    return n > 1e-9 ? FxVec{a.x / n, a.y / n, a.z / n} : FxVec{0, 1, 0};
}

// `words`: the marker's (effects.cpp). False: the picture stays as it is.
bool fx_fill(FxJob &f, const std::uint32_t *words) {
    // No weather and no clouds' shadows under a castle's roof; and the ground is wet only where it rains, the game's own rain or the player's.
    constexpr int kRain = 5;
    if (words[E::kPlace] & E::kIndoors) f.on[E::kWeather] = f.on[E::kClouds] = 0;
    if (!(words[E::kPlace] & E::kRains) && f.on[E::kWeather] != kRain) f.on[E::kWet] = 0;
    const E::Values &on = f.on;
    const auto real = [&](int i) { float x; std::memcpy(&x, words + i, 4); return static_cast<double>(x); };
    const auto put = [&](int at, double a, double b, double c, double d) { f.v[at][0] = static_cast<float>(a), f.v[at][1] = static_cast<float>(b), f.v[at][2] = static_cast<float>(c), f.v[at][3] = static_cast<float>(d); };
    double m[16], inverse[16];
    for (int i = 0; i < 16; ++i) {
        m[i] = real(E::kMatrix + i);
        if (!std::isfinite(m[i])) return false;
    }
    const FxVec toward{m[3], m[7], m[11]};
    const double length = std::sqrt(dot(toward, toward));
    if (length < 1e-6 || !fx_invert(m, inverse)) return false;
    const FxVec forward = unit(toward);
    // z = A + B / w on the screen; the camera is where x, y and w are all nothing.
    const double A = (m[2] * m[3] + m[6] * m[7] + m[10] * m[11]) / (length * length), B = m[14] - A * m[15];
    if (!(B > 1.0) || A > 2.0) return false;
    const FxVec eye{inverse[8] * B, inverse[9] * B, inverse[10] * B};
    for (int i = 0; i < 4; ++i) put(i, inverse[i * 4], inverse[i * 4 + 1], inverse[i * 4 + 2], inverse[i * 4 + 3]);
    const double fog_from = real(E::kFog), fog_to = real(E::kFog + 1);
    const bool foggy = std::isfinite(fog_from) && std::isfinite(fog_to) && fog_to > fog_from + 1 && fog_to < 1e6;
    put(36, m[0], m[4], m[8], foggy ? fog_from : 1e6);
    put(37, m[1], m[5], m[9], foggy ? fog_to : 2e6);
    put(38, m[3], m[7], m[11], 0);

    static double before[4][16];
    static FxVec eye_before[4], forward_before[4];
    static std::uint32_t frame_before[4] = {};
    const std::uint32_t view_index = words[E::kView] & 3u, frame = words[E::kFrame];
    const FxVec step{eye.x - eye_before[view_index].x, eye.y - eye_before[view_index].y, eye.z - eye_before[view_index].z};
    // (a cut to another place is no movement)
    const bool moved_on = f.moved_on = frame_before[view_index] && frame - frame_before[view_index] <= 4 && dot(step, step) < 300.0 * 300.0 && dot(forward, forward_before[view_index]) > 0.9;
    for (int i = 0; i < 4; ++i) {
        const double *from = moved_on ? before[view_index] : m;
        put(4 + i, from[i * 4], from[i * 4 + 1], from[i * 4 + 2], from[i * 4 + 3]);
    }
    std::memcpy(before[view_index], m, sizeof m);
    eye_before[view_index] = eye, forward_before[view_index] = forward, frame_before[view_index] = frame;

    put(10, A, B, length, on[E::kSkin]);
    put(11, eye.x, eye.y, eye.z, 0);
    const FxVec man{real(E::kTarget), real(E::kTarget + 1), real(E::kTarget + 2)};
    const FxVec to_man{man.x - eye.x, man.y - eye.y, man.z - eye.z};
    const double man_away = std::isfinite(dot(to_man, forward)) ? std::clamp(dot(to_man, forward), 200.0, 2500.0) : 600.0, man_w = man_away * length;
    put(30, forward.x, forward.y, forward.z, (g_options.widescreen ? 9.0 / 16.0 : 3.0 / 4.0) * (640.0 / 224.0));
    put(31, man.x, std::isfinite(man.y) ? man.y + 144.0 : eye.y + 200.0, man.z, 0);
    // Pixels a unit across and down at w = 1, and which way across and down are in the world.
    const auto across = [&](int column, int row) {
        FxVec c{m[column], m[4 + column], m[8 + column]};
        const double k = dot(c, forward);
        c = {c.x - k * forward.x, c.y - k * forward.y, c.z - k * forward.z};
        const FxVec u = unit(c);
        put(row, u.x, u.y, u.z, 0);
        return std::sqrt(dot(c, c));
    };
    const double px = across(0, 39), py = across(1, 40);
    const bool wants_normals = on[E::kShadows] || on[E::kLighting] || on[E::kShade] || on[E::kShafts] || on[E::kWet] || on[E::kMetal] || on[E::kSkin];
    put(33, px, py, wants_normals, 0);

    // The light: the game's own is not known (its people and maps are lit beforehand), so a sun stands still over every map.
    static constexpr double kHeights[3] = {0.88, 0.68, 0.46};
    const double low = kHeights[on[E::kSun]], side = std::sqrt(1 - low * low);
    const FxVec level = unit({0.80, 0, -0.60}), way{level.x * side, low, level.z * side};
    static constexpr double kSunlight[3][3] = {{1.0, 0.97, 0.90}, {1.0, 0.92, 0.78}, {1.0, 0.80, 0.56}};
    const int shadows = on[E::kShadows];
    put(12, way.x, way.y, way.z, shadows ? 0.48 : 0.0);
    put(34, on[E::kLighting], kSunlight[on[E::kSun]][0], kSunlight[on[E::kSun]][1], kSunlight[on[E::kSun]][2]);

    // Shadow maps: each covers the view up to its reach, the first the finest.
    static constexpr struct { std::uint32_t size, count; double reach[3]; double soft; int taps; } kSteps[5] = {
        {0, 0, {}, 0, 0}, {1024, 2, {750, 2800, 0}, 3.0, 4}, {2048, 2, {900, 4200, 0}, 5.0, 8}, {2048, 3, {700, 2000, 6000}, 6.0, 12}, {2720, 3, {700, 2200, 8000}, 6.0, 20}};
    auto shape = kSteps[shadows];
    if (const int far = graphics_settings().shadow_distance; far && shape.count) {  // SHADOW DISTANCE: the outer maps reach farther, on larger maps
        for (std::uint32_t c = 1; c < static_cast<std::uint32_t>(shape.count); ++c) shape.reach[c] *= c + 1 == static_cast<std::uint32_t>(shape.count) ? (far == 1 ? 1.6 : 2.4) : (far == 1 ? 1.25 : 1.5);
        shape.size = std::min(shape.size * 3 / 2, 2720u);
    }
    f.shadow_size = shape.size;
    const double tan_x = 320.0 * length / px, tan_y = 112.0 * length / py, t2 = tan_x * tan_x + tan_y * tan_y;
    const FxVec right = unit(cross({0, 0, 1}, way)), up = cross(way, right);
    for (std::uint32_t c = 0; c < shape.count; ++c) {
        const double reach = shape.reach[c], ahead = t2 < 1 ? reach * (1 + t2) / 2 : reach, r = t2 < 1 ? ahead : reach * std::sqrt(t2), texel = 2 * r / shape.size, deep = r + 1200;
        const FxVec at{eye.x + forward.x * ahead, eye.y + forward.y * ahead, eye.z + forward.z * ahead};
        // Whole steps of the map only, or the shadows' edges would swim as the camera moves.
        const double cx = std::floor(dot(right, at) / texel) * texel, cy = std::floor(dot(up, at) / texel) * texel, cz = dot(way, at);
        put(13 + c * 3, right.x / r, right.y / r, right.z / r, -cx / r);
        put(14 + c * 3, up.x / r, up.y / r, up.z / r, -cy / r);
        put(15 + c * 3, way.x / (2 * deep), way.y / (2 * deep), way.z / (2 * deep), 0.5 - cz / (2 * deep));
        f.v[32][c] = static_cast<float>(2 * r);
    }
    put(22, shape.count, shape.size ? 1.0 / shape.size : 0, shape.soft, shape.taps);
    const double far_end = shape.count ? shape.reach[shape.count - 1] : 0;
    g_fx_caster_z = far_end > 0 ? static_cast<std::uint32_t>(std::max(A + B / (far_end * 1.3 * length), 0.0)) : ~0u;
    static constexpr double kShade[4][3] = {{0, 0, 0}, {0.6, 45, 8}, {0.85, 60, 12}, {1.0, 80, 20}};
    const auto &shade = kShade[on[E::kShade]];
    put(23, shade[0], shade[1], shade[2], far_end);
    static constexpr double kGlow[4][2] = {{0, 1}, {0.35, 0.72}, {0.60, 0.64}, {0.95, 0.55}};
    put(24, kGlow[on[E::kGlow]][0], kGlow[on[E::kGlow]][1], 1.0 / (1.0 + 0.13 * on[E::kGamma]), on[E::kMetal]);
    const int far = on[E::kFocus];
    static constexpr double kFocus[4][3] = {{2000, 5000, 0.0038}, {2000, 5000, 0.0038}, {1000, 2800, 0.0080}, {450, 1700, 0.0125}};  // sharp so far behind the player, full from there, how much
    put(25, man_w + kFocus[far][0] * length, kFocus[far][1] * length, kFocus[far][2], man_w);
    put(26, moved_on ? on[E::kMotion] * 0.45 : 0.0, on[E::kHaze] == 2 ? 0.00020 : on[E::kHaze] * 0.00007, 420, on[E::kSharpen] * 0.055);
    static const int show = std::atoi(os::env("PS2_FX_SHOW").c_str());  // (test aid: 1 only what the light does, grey where nothing; 2 which way everything faces)
    put(28, on[E::kGrain] * 0.045, on[E::kColours], on[E::kEdges] != 0, show);
    f.v[27][3] = static_cast<float>(on[E::kCorners] * 0.32);
    f.v[9][3] = static_cast<float>(frame & 1023u);
    const double seconds = (frame - static_cast<double>(between::behind())) / 59.94;
    put(41, on[E::kShafts] * 0.5, on[E::kClouds] * 0.32, on[E::kWet] == 1 ? 0.7 : on[E::kWet] * 0.5, std::fmod(seconds, 4096.0));

    // Weather: how many, how large (half across), the box round the view they fill, and the wind, in units a second.
    static constexpr struct { int count; double size, box, wind[3]; } kWeather[7] = {
        {0, 0, 1, {}}, {1100, 3.0, 1700, {70, 42, 30}}, {650, 4.6, 1700, {90, 60, 30}}, {1800, 0.9, 1300, {14, -5, 9}},
        {170, 5.0, 2200, {4, 0, 3}}, {7000, 24.0, 1500, {120, 1500, 50}}, {9000, 1.6, 1600, {40, 78, 22}}};
    const auto &w = kWeather[on[E::kWeather]];
    put(42, on[E::kWeather], w.count, w.size, w.box);
    put(43, 0, 0, 0, on[E::kFringe] * 0.012);
    for (int i = 0; i < 3; ++i) f.v[43][i] = static_cast<float>(seconds * w.wind[i] / w.box - std::floor(seconds * w.wind[i] / w.box));
    put(44, forward.x * w.box * 0.40, forward.y * w.box * 0.40, forward.z * w.box * 0.40, 0);
    return true;
}

bool fx_numbers(FxJob &f, const FxRaw &r, const std::uint32_t *words) {
    if (!fx_fill(f, words)) return false;
    f.width = r.width(), f.height = r.height();
    f.right = (r.x1 + 1) * g_scale;
    f.bottom = (r.y1 + 1) * g_scale;
    const auto put = [&](int at, double a, double b, double p, double q) { f.v[at][0] = static_cast<float>(a), f.v[at][1] = static_cast<float>(b), f.v[at][2] = static_cast<float>(p), f.v[at][3] = static_cast<float>(q); };
    put(8, f.width, f.height, 1.0 / f.width, 1.0 / f.height);
    put(9, g_scale, r.left, r.top, f.v[9][3]);
    put(29, r.x0 * g_scale, r.y0 * g_scale, f.right - 1.0, f.bottom - 1.0);
    put(27, (r.fog & 0xFFu) / 255.0, (r.fog >> 8 & 0xFFu) / 255.0, (r.fog >> 16 & 0xFFu) / 255.0, f.v[27][3]);
    put(35, r.row[1], r.row[2], r.row[5], r.row[6]);
    return true;
}

// The game's round shadows: the only shapes with this alpha test (ones that pass write no depth).
bool fx_blob(const State &st, std::uint64_t attr) {
    const Context &c = st.ctx[(attr >> 9) & 1u];
    return (attr & 0x10u) == 0 && (attr & 0x60u) == 0x60u && (c.test & 0x3FFFu) == 0x1FF9u;
}

// ---- Metal: which picture sheet lies where in graphics memory, and which of its shapes are metal (metal.inl)
std::uint8_t g_fx_sheets[0x4000];  // by address: 1 + its place in kFxMetalSheets; 0: another picture

void fx_sheet(std::uint32_t dbp, std::uint64_t key) {
    static_assert(std::size(kFxMetalSheets) < 255);
    const auto end = std::end(kFxMetalSheets), at = std::lower_bound(std::begin(kFxMetalSheets), end, key, [](const FxMetalSheet &s, std::uint64_t k) { return s.key < k; });
    g_fx_sheets[dbp & 0x3FFFu] = at != end && at->key == key ? static_cast<std::uint8_t>(1 + (at - std::begin(kFxMetalSheets))) : 0;
}

// What a triangle shows: metal (1 to 3, how much), 4 skin, 5 hair, 0 anything else, by where its middle lies on its sheet.
// fx_metal_sheet: what is metal on this sheet, nullptr when nothing is; fx_metal_at: one triangle of it (crowd.inl asks from several threads).
const std::uint8_t *fx_metal_sheet(std::uint64_t tex0, std::uint32_t flags, std::uint8_t &half) {
    if ((flags & 18u) != 2u) return nullptr;
    static const bool weapons = [] {  // their sheet is sent once, as the game starts: a run that begins from a saved state has not seen it
        if (!g_fx_sheets[0x2F80]) fx_sheet(0x2F80, kFxWeapons);
        return true;
    }();
    (void)weapons;
    const std::uint8_t which = g_fx_sheets[tex0 & 0x3FFFu];
    if (!which) return nullptr;
    const FxMetalSheet &sheet = kFxMetalSheets[which - 1];
    using Grid = std::array<std::uint8_t, 64 * 256>;  // in steps of four dots
    static std::unique_ptr<Grid> grids[std::size(kFxMetalSheets)];
    std::unique_ptr<Grid> &grid = grids[which - 1];
    if (!grid) {
        grid = std::make_unique<Grid>();
        for (std::size_t i = 0; i < grid->size(); ++i) {
            const int x = static_cast<int>(i % 64) * 4 + 2, y = static_cast<int>(i / 64) * 4 + 2;
            for (int n = sheet.first; n < sheet.first + sheet.count; ++n) {
                const FxMetalBox &b = kFxMetalBoxes[n];
                if (x < b.x0 || x >= b.x1 || y < b.y0 || y >= b.y1) continue;
                (*grid)[i] = static_cast<std::uint8_t>(b.much);
                break;
            }
        }
    }
    half = static_cast<std::uint8_t>(sheet.half);
    return grid->data();
}
std::uint32_t fx_metal_at(const Vertex *v, std::uint64_t tex0, const std::uint8_t *grid, std::uint8_t half) {
    if (!(v[0].q > 0) || !(v[1].q > 0) || !(v[2].q > 0)) return 0;
    typedef float F4 __attribute__((vector_size(16)));
    const F4 st = (F4{v[0].s, v[0].t, 0, 0} / F4{v[0].q, v[0].q, 1, 1} + F4{v[1].s, v[1].t, 0, 0} / F4{v[1].q, v[1].q, 1, 1} + F4{v[2].s, v[2].t, 0, 0} / F4{v[2].q, v[2].q, 1, 1}) / F4{3, 3, 3, 3};
    const float s = st[0], t = st[1];
    if (!(std::fabs(s) < 64) || !(std::fabs(t) < 64)) return 0;
    const int x = static_cast<int>((s - std::floor(s)) * static_cast<float>(1u << (tex0 >> 26 & 15u))), y = static_cast<int>((t - std::floor(t)) * static_cast<float>(1u << (tex0 >> 30 & 15u))) << half;
    return x < 256 && y < 1024 ? grid[static_cast<std::size_t>(y / 4 * 64 + x / 4)] : 0;
}
std::uint32_t fx_metal(const Vertex *v, std::uint64_t tex0, std::uint32_t flags) {
    std::uint8_t half = 0;
    const std::uint8_t *const grid = fx_metal_sheet(tex0, flags, half);
    return grid ? fx_metal_at(v, tex0, grid, half) : 0;
}
