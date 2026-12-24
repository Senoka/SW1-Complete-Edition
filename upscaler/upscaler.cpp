// See upscaler.h. Built by build.sh with Microsoft's compiler, as NVIDIA's library needs it.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers.h>
#include <api/include/ffx_api_loader.h>
#include <api/include/dx12/ffx_api_dx12.h>
#include <upscalers/include/ffx_upscale.h>
#include "upscaler.h"

using Microsoft::WRL::ComPtr;

namespace {

constexpr int kSlots = 4;
constexpr const char *kProject = "6f0c5e5a-3c52-4f0e-9d0b-53573143450a";  // our own number for the program, as the SDK asks for

ComPtr<ID3D12Device> g_device;
ComPtr<ID3D12CommandQueue> g_queue;
struct Slot {
    ComPtr<ID3D12CommandAllocator> allocator;
    UINT64 done = 0;
};
Slot g_slots[kSlots];
ComPtr<ID3D12GraphicsCommandList> g_list;
ComPtr<ID3D12Fence> g_fence;
HANDLE g_event = nullptr;
UINT64 g_serial = 0;

uint32_t g_can = 0;
std::string g_text[3];

NVSDK_NGX_Parameter *g_ngx = nullptr;
NVSDK_NGX_Handle *g_dlss = nullptr;
ffxFunctions g_ffx{};
ffxContext g_fsr = nullptr;
int g_kind = 0;  // which one holds memory, and for which sizes
uint32_t g_size[4] = {};

void wait_for(UINT64 serial) {
    if (!serial || g_fence->GetCompletedValue() >= serial) return;
    g_fence->SetEventOnCompletion(serial, g_event);
    WaitForSingleObject(g_event, 5000);
}

void let_go() {
    wait_for(g_serial);
    if (g_dlss) NVSDK_NGX_D3D12_ReleaseFeature(g_dlss);
    if (g_fsr) g_ffx.DestroyContext(&g_fsr, nullptr);
    g_dlss = nullptr, g_fsr = nullptr, g_kind = 0;
}

std::string number(unsigned r) {
    char text[32];
    std::snprintf(text, sizeof text, " (0x%08X)", r);
    return text;
}

void find_dlss(const wchar_t *folder, const wchar_t *data) {
    std::string &text = g_text[SWCE_DLSS];
    if (GetFileAttributesW((std::wstring(folder) + L"\\nvngx_dlss.dll").c_str()) == INVALID_FILE_ATTRIBUTES) {
        text = "nvngx_dlss.dll is not there";
        return;
    }
    NVSDK_NGX_FeatureCommonInfo info{};
    info.PathListInfo.Path = &folder;
    info.PathListInfo.Length = 1;
    NVSDK_NGX_Result r = NVSDK_NGX_D3D12_Init_with_ProjectID(kProject, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.1", data, g_device.Get(), &info);
    if (NVSDK_NGX_SUCCEED(r)) r = NVSDK_NGX_D3D12_GetCapabilityParameters(&g_ngx);
    if (NVSDK_NGX_FAILED(r)) {
        text = "not on this graphics card" + number(static_cast<unsigned>(r));
        return;
    }
    int can = 0, old_driver = 0;
    g_ngx->Get(NVSDK_NGX_Parameter_SuperSampling_Available, &can);
    g_ngx->Get(NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, &old_driver);
    if (!can) {
        text = old_driver ? "needs a newer NVIDIA driver" : "not on this graphics card";
        return;
    }
    text = "DLSS 4.5 (SDK 310.6)";
    g_can |= 1u << SWCE_DLSS;
}

void find_fsr(const wchar_t *folder) {
    std::string &text = g_text[SWCE_FSR];
    // (the loader looks for its upscaler beside itself)
    const HMODULE loader = LoadLibraryExW((std::wstring(folder) + L"\\amd_fidelityfx_loader_dx12.dll").c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!loader) {
        text = "amd_fidelityfx_loader_dx12.dll is not there";
        return;
    }
    ffxLoadFunctions(&g_ffx, loader);
    if (!g_ffx.CreateContext || !g_ffx.DestroyContext || !g_ffx.Dispatch || !g_ffx.Query) {
        text = "its files do not fit";
        return;
    }
    uint64_t count = 0;
    ffxQueryDescGetVersions q{};
    q.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    q.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    q.device = g_device.Get();
    q.outputCount = &count;
    if (g_ffx.Query(nullptr, &q.header) != FFX_API_RETURN_OK || !count) {
        text = "not on this system";
        return;
    }
    const char *names[16] = {};
    uint64_t ids[16] = {};
    if (count > 16) count = 16;
    q.versionIds = ids;
    q.versionNames = names;
    g_ffx.Query(nullptr, &q.header);
    text = "FSR";
    for (uint64_t i = 0; i < count; ++i) text += (i ? ", " : " ") + std::string(names[i] ? names[i] : "?");  // the first is the one it takes by itself
    g_can |= 1u << SWCE_FSR;
}

bool make(int kind, const SwceUpscale &p) {
    if (kind == SWCE_DLSS) {
        NVSDK_NGX_DLSS_Create_Params c{};
        c.Feature.InWidth = p.width, c.Feature.InHeight = p.height;
        c.Feature.InTargetWidth = p.out_width, c.Feature.InTargetHeight = p.out_height;
        const bool same = p.width == p.out_width && p.height == p.out_height;
        c.Feature.InPerfQualityValue = same ? NVSDK_NGX_PerfQuality_Value_DLAA : NVSDK_NGX_PerfQuality_Value_MaxPerf;
        c.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted;
        // The model of DLSS 4.5 by its name, so that no later one takes its place.
        for (const char *name : {NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced,
                                 NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance})
            NVSDK_NGX_Parameter_SetUI(g_ngx, name, NVSDK_NGX_DLSS_Hint_Render_Preset_M);
        const NVSDK_NGX_Result r = NGX_D3D12_CREATE_DLSS_EXT(g_list.Get(), 1, 1, &g_dlss, g_ngx, &c);
        if (NVSDK_NGX_SUCCEED(r)) return true;
        g_dlss = nullptr;
        g_text[kind] = "could not start" + number(static_cast<unsigned>(r));
        return false;
    }
    ffxCreateBackendDX12Desc backend{};
    backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12;
    backend.device = g_device.Get();
    ffxCreateContextDescUpscaleVersion version{};
    version.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION;
    version.header.pNext = &backend.header;
    version.version = FFX_UPSCALER_VERSION;
    ffxCreateContextDescUpscale c{};
    c.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE;
    c.header.pNext = &version.header;
    c.flags = FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_DEPTH_INFINITE | FFX_UPSCALE_ENABLE_NON_LINEAR_COLORSPACE;
    c.maxRenderSize = {p.width, p.height};
    c.maxUpscaleSize = {p.out_width, p.out_height};
    const ffxReturnCode_t r = g_ffx.CreateContext(&g_fsr, &c.header, nullptr);
    if (r == FFX_API_RETURN_OK) return true;
    g_fsr = nullptr;
    g_text[kind] = "could not start" + number(r);
    return false;
}

bool draw(int kind, const SwceUpscale &p, bool fresh) {
    auto *color = static_cast<ID3D12Resource *>(p.color), *depth = static_cast<ID3D12Resource *>(p.depth);
    auto *motion = static_cast<ID3D12Resource *>(p.motion), *out = static_cast<ID3D12Resource *>(p.out);
    if (kind == SWCE_DLSS) {
        NVSDK_NGX_D3D12_DLSS_Eval_Params e{};
        e.Feature.pInColor = color;
        e.Feature.pInOutput = out;
        e.pInDepth = depth;
        e.pInMotionVectors = motion;
        e.InJitterOffsetX = p.jitter_x, e.InJitterOffsetY = p.jitter_y;
        e.InRenderSubrectDimensions = {p.width, p.height};
        e.InReset = p.reset || fresh;
        e.InMVScaleX = e.InMVScaleY = 1.0f;
        e.InFrameTimeDeltaInMsec = p.frame_ms;
        const NVSDK_NGX_Result r = NGX_D3D12_EVALUATE_DLSS_EXT(g_list.Get(), g_dlss, g_ngx, &e);
        if (NVSDK_NGX_SUCCEED(r)) return true;
        g_text[kind] = "could not draw" + number(static_cast<unsigned>(r));
        return false;
    }
    ffxDispatchDescUpscale d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = g_list.Get();
    d.color = ffxApiGetResourceDX12(color, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.depth = ffxApiGetResourceDX12(depth, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.motionVectors = ffxApiGetResourceDX12(motion, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.output = ffxApiGetResourceDX12(out, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    d.jitterOffset = {p.jitter_x, p.jitter_y};
    d.motionVectorScale = {1.0f, 1.0f};
    d.renderSize = {p.width, p.height};
    d.upscaleSize = {p.out_width, p.out_height};
    d.frameTimeDelta = p.frame_ms;
    d.preExposure = 1.0f;
    d.reset = p.reset || fresh;
    d.cameraNear = FLT_MAX;  // (inverted and endless: the two change places)
    d.cameraFar = p.near_plane;
    d.cameraFovAngleVertical = p.fov_y;
    d.viewSpaceToMetersFactor = 0.01f;
    d.flags = FFX_UPSCALE_FLAG_NON_LINEAR_COLOR_SRGB;
    const ffxReturnCode_t r = g_ffx.Dispatch(&g_fsr, &d.header);
    if (r == FFX_API_RETURN_OK) return true;
    g_text[kind] = "could not draw" + number(r);
    return false;
}

}  // namespace

extern "C" {

__declspec(dllexport) uint32_t swce_upscaler_init(uint32_t version, void *device, void *queue, const wchar_t *folder, const wchar_t *data) {
    if (version != SWCE_UPSCALER_VERSION || !device || !queue) return 0;
    if (g_device) return g_can;
    g_device = static_cast<ID3D12Device *>(device);
    g_queue = static_cast<ID3D12CommandQueue *>(queue);
    g_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    bool made = SUCCEEDED(g_device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence)));
    for (Slot &s : g_slots) made = made && SUCCEEDED(g_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s.allocator)));
    made = made && SUCCEEDED(g_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_slots[0].allocator.Get(), nullptr, IID_PPV_ARGS(&g_list))) && SUCCEEDED(g_list->Close());
    if (!made) return 0;
    find_fsr(folder);
    find_dlss(folder, data);
    return g_can;
}

__declspec(dllexport) const char *swce_upscaler_text(int32_t kind) { return kind == SWCE_FSR || kind == SWCE_DLSS ? g_text[kind].c_str() : ""; }

__declspec(dllexport) int32_t swce_upscaler_run(int32_t kind, const SwceUpscale *picture) {
    if ((kind != SWCE_FSR && kind != SWCE_DLSS) || !(g_can & 1u << kind)) return 0;
    const SwceUpscale &p = *picture;
    const uint32_t size[4] = {p.width, p.height, p.out_width, p.out_height};
    const bool fresh = g_kind != kind || std::memcmp(size, g_size, sizeof size) != 0;
    if (fresh) let_go();
    Slot &s = g_slots[(g_serial + 1) % kSlots];
    wait_for(s.done);
    if (FAILED(s.allocator->Reset()) || FAILED(g_list->Reset(s.allocator.Get(), nullptr))) return 0;
    bool good = !fresh || make(kind, p);
    if (good) {
        g_kind = kind;
        std::memcpy(g_size, size, sizeof size);
        constexpr D3D12_RESOURCE_STATES kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kWrite = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        constexpr D3D12_RESOURCE_STATES kShown = kRead | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
        D3D12_RESOURCE_BARRIER b[4] = {};
        const auto change = [&](int i, void *what, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
            b[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b[i].Transition = {static_cast<ID3D12Resource *>(what), D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
        };
        change(0, p.color, kWrite, kRead), change(1, p.depth, kWrite, kRead), change(2, p.motion, kWrite, kRead), change(3, p.out, kShown, kWrite);
        g_list->ResourceBarrier(4, b);
        good = draw(kind, p, fresh);
        for (D3D12_RESOURCE_BARRIER &one : b) std::swap(one.Transition.StateBefore, one.Transition.StateAfter);
        g_list->ResourceBarrier(4, b);
    }
    if (!good) g_can &= ~(1u << kind);
    if (FAILED(g_list->Close())) return 0;
    ID3D12CommandList *const lists[] = {g_list.Get()};
    g_queue->ExecuteCommandLists(1, lists);
    g_queue->Signal(g_fence.Get(), ++g_serial);
    s.done = g_serial;
    return good;
}

__declspec(dllexport) void swce_upscaler_rest() {
    if (g_device) let_go();
}

}
