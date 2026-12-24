// Finds swce_upscaler.dll (FSR and DLSS, tools/upscaler) beside the program and asks it what this PC can do. upscale.inl uses it.
#include "upscaler.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <string>
#endif

namespace ps2::gs::gpu {

SwceUpscalerRun g_upscaler_run = nullptr;
SwceUpscalerRest g_upscaler_rest = nullptr;
SwceUpscalerText g_upscaler_text = nullptr;

// Bits: 1 << kind (upscaler.h) that can be used.
uint32_t upscaler_load(void *device, void *queue) {
#ifdef _WIN32
    if (!device || !queue) {
        std::fprintf(stderr, "[upscaler] FSR and DLSS need Direct3D 12\n");
        return 0;
    }
    std::wstring folder(1024, L'\0');
    folder.resize(GetModuleFileNameW(nullptr, folder.data(), 1024));
    folder.resize(folder.find_last_of(L"\\/") == std::wstring::npos ? 0 : folder.find_last_of(L"\\/"));
    wchar_t temp[MAX_PATH + 1] = {};
    GetTempPathW(MAX_PATH, temp);
    const HMODULE m = LoadLibraryW((folder + L"\\swce_upscaler.dll").c_str());
    if (!m) {
        std::fprintf(stderr, "[upscaler] swce_upscaler.dll is not there: no FSR and no DLSS\n");
        return 0;
    }
    const auto find = [m](const char *name) { return reinterpret_cast<void *>(GetProcAddress(m, name)); };
    const auto init = reinterpret_cast<SwceUpscalerInit>(find("swce_upscaler_init"));
    g_upscaler_text = reinterpret_cast<SwceUpscalerText>(find("swce_upscaler_text"));
    g_upscaler_run = reinterpret_cast<SwceUpscalerRun>(find("swce_upscaler_run"));
    g_upscaler_rest = reinterpret_cast<SwceUpscalerRest>(find("swce_upscaler_rest"));
    if (!init || !g_upscaler_text || !g_upscaler_run || !g_upscaler_rest) return 0;
    const uint32_t can = init(SWCE_UPSCALER_VERSION, device, queue, folder.c_str(), temp);
    std::fprintf(stderr, "[upscaler] FSR: %s. DLSS: %s\n", g_upscaler_text(SWCE_FSR), g_upscaler_text(SWCE_DLSS));
    return can;
#else
    (void)device, (void)queue;
    return 0;
#endif
}

}  // namespace ps2::gs::gpu
