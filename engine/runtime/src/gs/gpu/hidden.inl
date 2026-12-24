// Part of gpu.cpp, after upscale.inl: the map of the scenery for hidden.cpp. walls() puts the work where the people begin in the drawing;
// encode_walls() carries it out; the map comes back without anybody waiting for it.

struct WallsBack {
    WGPUBuffer buffer = nullptr;
    int state = 0;  // 0 free, 1 written by the work being put together, 2 on its way, 3 here
    std::uint32_t serial = 0;
    float left = 0, top = 0;
} g_walls_back[4];
bool g_walls_open = false;  // one is in state 1
ps2::hidden::Scene g_walls_scene;

// The people of a picture begin (gs.cpp). `serial`: its number.
void walls(const State &s, std::uint32_t serial) {
    if (!serial || g_mode == Mode::off || hw::enabled() || !fx_ready()) return;
    emit_all();
    std::uint64_t attr = s.prim;
    if (!(s.prmodecont & 1u)) attr = (s.prim & 7u) | (s.prmode & ~7ull);
    std::uint32_t row[kSetupWords] = {};
    make_setup(s, attr, row);
    const Context &c = s.ctx[(attr >> 9) & 1u];
    if (!row[2] || row[2] > 16) return;
    FxJob f;
    f.walls = serial;
    f.v[9][0] = static_cast<float>(g_scale);
    f.v[9][1] = static_cast<float>(c.xyoffset & 0xFFFFu) / 16.0f, f.v[9][2] = static_cast<float>((c.xyoffset >> 32) & 0xFFFFu) / 16.0f;
    f.v[35][0] = static_cast<float>(row[1]), f.v[35][1] = static_cast<float>(row[2]), f.v[35][2] = static_cast<float>(row[5]), f.v[35][3] = static_cast<float>(row[6]);
    g_commands.push_back({kFx, static_cast<std::uint32_t>(g_fx_jobs.size()), 0, 0});
    g_fx_jobs.push_back(std::move(f));
    if (g_fx_jobs.size() >= kFxSlots) flush_all();
}

void encode_walls(WGPUCommandEncoder enc, const FxJob &f, std::uint32_t slot) {
    WallsBack *back = nullptr;
    for (WallsBack &b : g_walls_back)
        if (!b.state) back = &b;
    if (!back || g_walls_open) return;  // the card is behind: this picture goes without
    constexpr std::uint32_t kRow = ps2::hidden::kWide * 4;
    static_assert(kRow % 256 == 0);
    if (!back->buffer) back->buffer = make_buffer(static_cast<std::uint64_t>(kRow) * ps2::hidden::kHigh, WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst);
    if (!g_fx_casters) g_fx_casters = make_buffer(g_fx_casters_size = 2u << 20, WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst);
    wgpuQueueWriteBuffer(g_queue, g_fx_params, slot * kFxSlotBytes, f.v, sizeof f.v);
    const WGPUTextureView map = fx_texture(kTexWalls, ps2::hidden::kWide, ps2::hidden::kHigh, WGPUTextureFormat_R32Float, kFxBoth | WGPUTextureUsage_CopySrc);
    const WGPUBuffer buffers[4] = {g_vram, g_tables, g_exact_depths, g_fx_casters};
    WGPUBindGroupEntry e[4] = {};
    for (std::uint32_t i = 0; i < 4; ++i) {
        e[i] = WGPU_BIND_GROUP_ENTRY_INIT;
        e[i].binding = i;
        e[i].buffer = buffers[i];
        e[i].size = WGPU_WHOLE_SIZE;
    }
    WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    d.layout = g_fx_memory_layout;
    d.entryCount = 4;
    d.entries = e;
    const WGPUBindGroup memory = wgpuDeviceCreateBindGroup(g_device, &d), textures = fx_group(slot, {.out32 = map}, nullptr);
    const WGPUComputePassEncoder pass = wgpuCommandEncoderBeginComputePass(enc, nullptr);
    wgpuComputePassEncoderSetPipeline(pass, g_fx_pipelines[kFxWalls]);
    wgpuComputePassEncoderSetBindGroup(pass, 0, textures, 0, nullptr);
    wgpuComputePassEncoderSetBindGroup(pass, 1, memory, 0, nullptr);
    wgpuComputePassEncoderDispatchWorkgroups(pass, ps2::hidden::kWide / 8, ps2::hidden::kHigh / 8, 1);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    from.texture = g_fx_tex[kTexWalls].texture;
    WGPUTexelCopyBufferInfo to = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    to.buffer = back->buffer;
    to.layout.bytesPerRow = kRow;
    to.layout.rowsPerImage = ps2::hidden::kHigh;
    const WGPUExtent3D size{ps2::hidden::kWide, ps2::hidden::kHigh, 1};
    wgpuCommandEncoderCopyTextureToBuffer(enc, &from, &to, &size);
    wgpuBindGroupRelease(memory);
    wgpuBindGroupRelease(textures);
    back->state = 1;
    back->serial = f.walls;
    back->left = f.v[9][1], back->top = f.v[9][2];
    g_walls_open = true;
}

// After every submit: asks for the map that went with it, and hands over what has come back.
void walls_after_submit() {
    if (g_walls_open) {
        g_walls_open = false;
        for (WallsBack &b : g_walls_back) {
            if (b.state != 1) continue;
            b.state = 2;
            WGPUBufferMapCallbackInfo cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
            cb.mode = WGPUCallbackMode_AllowProcessEvents;
            cb.callback = [](WGPUMapAsyncStatus status, WGPUStringView, void *which, void *) { static_cast<WallsBack *>(which)->state = status == WGPUMapAsyncStatus_Success ? 3 : 0; };
            cb.userdata1 = &b;
            wgpuBufferMapAsync(b.buffer, WGPUMapMode_Read, 0, static_cast<std::size_t>(ps2::hidden::kWide * ps2::hidden::kHigh) * 4, cb);
        }
    }
    WallsBack *newest = nullptr;
    for (WallsBack &b : g_walls_back)
        if (b.state == 3 && (!newest || static_cast<std::int32_t>(b.serial - newest->serial) > 0)) newest = &b;
    if (!newest) return;
    const std::size_t bytes = g_walls_scene.depth.size() * sizeof(float);
    if (const void *map = wgpuBufferGetConstMappedRange(newest->buffer, 0, bytes)) {
        std::memcpy(g_walls_scene.depth.data(), map, bytes);
        g_walls_scene.serial = newest->serial, g_walls_scene.left = newest->left, g_walls_scene.top = newest->top;
        ps2::hidden::hand_over(g_walls_scene);
    }
    for (WallsBack &b : g_walls_back)
        if (b.state == 3) wgpuBufferUnmap(b.buffer), b.state = 0;
}
