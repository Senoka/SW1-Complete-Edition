// try.exe <folder with the makers' files>: does each upscaler take the shapes of this game's pictures (samples higher than wide)?
// Draws a slanted black and white edge pattern, jittered, and says how close the result is to the pattern drawn at the full size.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "upscaler.h"
using Microsoft::WRL::ComPtr;

ComPtr<ID3D12Device> dev;
ComPtr<ID3D12CommandQueue> queue;
ComPtr<ID3D12CommandAllocator> alloc;
ComPtr<ID3D12GraphicsCommandList> list;
ComPtr<ID3D12Fence> fence;
UINT64 serial = 0;

void go() {
    list->Close();
    ID3D12CommandList *l[] = {list.Get()};
    queue->ExecuteCommandLists(1, l);
    queue->Signal(fence.Get(), ++serial);
    while (fence->GetCompletedValue() < serial) Sleep(0);
    alloc->Reset();
    list->Reset(alloc.Get(), nullptr);
}
ComPtr<ID3D12Resource> texture(UINT w, UINT h, DXGI_FORMAT f, D3D12_RESOURCE_STATES s) {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT};
    D3D12_RESOURCE_DESC d{D3D12_RESOURCE_DIMENSION_TEXTURE2D, 0, w, h, 1, 1, f, {1, 0}, D3D12_TEXTURE_LAYOUT_UNKNOWN, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
    ComPtr<ID3D12Resource> r;
    dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, s, nullptr, IID_PPV_ARGS(&r));
    return r;
}
ComPtr<ID3D12Resource> buffer(UINT64 n, D3D12_HEAP_TYPE t) {
    D3D12_HEAP_PROPERTIES hp{t};
    D3D12_RESOURCE_DESC d{D3D12_RESOURCE_DIMENSION_BUFFER, 0, n, 1, 1, 1, DXGI_FORMAT_UNKNOWN, {1, 0}, D3D12_TEXTURE_LAYOUT_ROW_MAJOR};
    ComPtr<ID3D12Resource> r;
    dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, t == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&r));
    return r;
}
void barrier(ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) {
    D3D12_RESOURCE_BARRIER x{};
    x.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, a, b};
    list->ResourceBarrier(1, &x);
}
// The scene: rings and slanted bars, 0..1 across and down. White or black only.
float scene(double u, double v) {
    const double a = std::sin((u * 1.78 * 0.97 + v * 0.23) * 260), b = std::sin(std::hypot(u * 1.78 - 0.9, v - 0.5) * 300);
    return (u < 0.5 ? a : b) > 0 ? 0.85f : 0.15f;
}
double halton(int i, int base) {
    double f = 1, r = 0;
    for (; i > 0; i /= base) f /= base, r += f * (i % base);
    return r;
}

int main(int argc, char **argv) {
    ComPtr<ID3D12Debug> debug;
    if (argc > 2 && SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(&debug)))) debug->EnableDebugLayer();
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&dev)))) return 1;
    D3D12_COMMAND_QUEUE_DESC qd{};
    dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue));
    dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
    dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&list));
    dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
    const HMODULE m = LoadLibraryA("swce_upscaler.dll");
    if (!m) return 2;
    const auto init = reinterpret_cast<SwceUpscalerInit>(GetProcAddress(m, "swce_upscaler_init"));
    const auto text = reinterpret_cast<SwceUpscalerText>(GetProcAddress(m, "swce_upscaler_text"));
    const auto run = reinterpret_cast<SwceUpscalerRun>(GetProcAddress(m, "swce_upscaler_run"));
    wchar_t folder[MAX_PATH], temp[MAX_PATH];
    MultiByteToWideChar(CP_ACP, 0, argc > 1 ? argv[1] : ".", -1, folder, MAX_PATH);
    GetFullPathNameW(folder, MAX_PATH, temp, nullptr);
    std::wstring where = temp;
    GetTempPathW(MAX_PATH, temp);
    uint32_t can = init(SWCE_UPSCALER_VERSION, dev.Get(), queue.Get(), where.c_str(), temp);
    for (int k = 1; k <= 2; ++k) std::printf("%s: %s, %s\n", k == 1 ? "FSR " : "DLSS", can & 1u << k ? "yes" : "no", text(k));
    const uint32_t shapes[][4] = {{2560, 896, 3840, 2160}, {1920, 672, 3840, 2160}, {1920, 672, 3840, 2016}, {2560, 896, 2560, 1440}, {1920, 672, 2560, 1440}, {1280, 448, 2560, 1344}, {1280, 448, 1920, 1080}, {640, 224, 1920, 672}, {2560, 896, 2560, 896}, {2560, 896, 1920, 1080}};
    for (int kind = 1; kind <= 2; ++kind)
        for (const auto &s : shapes)
            for (int sign = 1; sign >= -1; sign -= 2) {
                const auto ready = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                auto color = texture(s[0], s[1], DXGI_FORMAT_R8G8B8A8_UNORM, D3D12_RESOURCE_STATE_COPY_DEST), depth = texture(s[0], s[1], DXGI_FORMAT_R32_FLOAT, D3D12_RESOURCE_STATE_COPY_DEST);
                auto motion = texture(s[0], s[1], DXGI_FORMAT_R16G16B16A16_FLOAT, D3D12_RESOURCE_STATE_UNORDERED_ACCESS), out = texture(s[2], s[3], DXGI_FORMAT_R8G8B8A8_UNORM, ready);
                const UINT pitch = (s[0] * 4 + 255) & ~255u, wide = (s[2] * 4 + 255) & ~255u;
                auto up = buffer(static_cast<UINT64>(pitch) * s[1], D3D12_HEAP_TYPE_UPLOAD), down = buffer(static_cast<UINT64>(wide) * s[3], D3D12_HEAP_TYPE_READBACK);
                BYTE *p = nullptr;
                up->Map(0, nullptr, reinterpret_cast<void **>(&p));
                const auto copy_in = [&](ID3D12Resource *to, DXGI_FORMAT f) {
                    D3D12_TEXTURE_COPY_LOCATION a{to, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX}, b{up.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT};
                    b.PlacedFootprint.Footprint = {f, s[0], s[1], 1, pitch};
                    list->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr);
                    barrier(to, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    go();
                };
                for (UINT y = 0; y < s[1]; ++y)
                    for (UINT x = 0; x < s[0]; ++x) reinterpret_cast<float *>(p + y * pitch)[x] = 0.05f;
                copy_in(depth.Get(), DXGI_FORMAT_R32_FLOAT);
                int done = 1;
                for (int i = 0; i < 40 && done; ++i) {
                    const double jx = halton(i % 32 + 1, 2) - 0.5, jy = halton(i % 32 + 1, 3) - 0.5;  // where in the pixel the scene is looked at
                    for (UINT y = 0; y < s[1]; ++y)
                        for (UINT x = 0; x < s[0]; ++x) {
                            const auto c = static_cast<uint32_t>(scene((x + 0.5 + jx) / s[0], (y + 0.5 + jy) / s[1]) * 255);
                            reinterpret_cast<uint32_t *>(p + y * pitch)[x] = c * 0x010101u | 0xFF000000u;
                        }
                    if (i) barrier(color.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST);
                    copy_in(color.Get(), DXGI_FORMAT_R8G8B8A8_UNORM);
                    SwceUpscale u{color.Get(), depth.Get(), motion.Get(), out.Get(), s[0], s[1], s[2], s[3], static_cast<float>(sign * jx), static_cast<float>(sign * jy), 20.0f, 0.8f, 16.7f, i == 0};
                    done = run(kind, &u);
                }
                double wrong = 0;
                if (done) {
                    barrier(out.Get(), ready, D3D12_RESOURCE_STATE_COPY_SOURCE);
                    D3D12_TEXTURE_COPY_LOCATION a{down.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT}, b{out.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX};
                    a.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, s[2], s[3], 1, wide};
                    list->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr);
                    go();
                    BYTE *q = nullptr;
                    down->Map(0, nullptr, reinterpret_cast<void **>(&q));
                    for (UINT y = 0; y < s[3]; ++y)
                        for (UINT x = 0; x < s[2]; ++x) {
                            double want = 0;
                            for (int k = 0; k < 4; ++k) want += scene((x + 0.25 + 0.5 * (k & 1)) / s[2], (y + 0.25 + 0.5 * (k >> 1)) / s[3]) / 4;
                            wrong += std::fabs(q[y * wide + x * 4] / 255.0 - want);
                        }
                }
                std::printf("%s %ux%u to %ux%u, jitter %+d: %s, off by %.4f\n", kind == 1 ? "FSR " : "DLSS", s[0], s[1], s[2], s[3], sign, done ? "drawn" : text(kind), wrong / s[2] / s[3]);
                std::fflush(stdout);
                if (!done) break;
            }
    ComPtr<ID3D12InfoQueue> said;
    if (SUCCEEDED(dev.As(&said)))
        for (UINT64 i = 0; i < std::min<UINT64>(said->GetNumStoredMessages(), 12); ++i) {
            SIZE_T n = 0;
            said->GetMessage(i, nullptr, &n);
            std::vector<char> b(n);
            auto *one = reinterpret_cast<D3D12_MESSAGE *>(b.data());
            said->GetMessage(i, one, &n);
            if (one->Severity <= D3D12_MESSAGE_SEVERITY_WARNING) std::printf("  debug: %.300s\n", one->pDescription);
        }
    return 0;
}
