/* swce_upscaler.dll: DLSS (NVIDIA) and FSR (AMD) behind one small C interface, for the game's Direct3D 12 pictures.
   The game loads it by hand: without the file, or on a card or system that has neither, it simply goes on without them. */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SWCE_UPSCALER_VERSION = 1 };
enum SwceUpscalerKind { SWCE_FSR = 1, SWCE_DLSS = 2 };

/* One picture. The resources are ID3D12Resource*, not in use by an open command list; `color`, `depth` and `motion` are in the
   state UNORDERED_ACCESS and `out` in PIXEL | NON_PIXEL_SHADER_RESOURCE, and are left so. */
typedef struct SwceUpscale {
    void *color, *depth, *motion, *out;
    uint32_t width, height, out_width, out_height;
    float jitter_x, jitter_y; /* the makers' sign: how far the picture is moved against its pixels' middles, in small pixels */
    float near_plane, fov_y;  /* depth = near_plane / distance (1 near, 0 endless); radians */
    float frame_ms;
    int32_t reset; /* another scene: forget the pictures before */
} SwceUpscale;

/* `device`, `queue`: ID3D12Device*, ID3D12CommandQueue*. `folder`: where the makers' files are; `data`: a folder for DLSS's notes.
   Answers bits: 1 << kind that can be used. */
typedef uint32_t (*SwceUpscalerInit)(uint32_t version, void *device, void *queue, const wchar_t *folder, const wchar_t *data);
typedef const char *(*SwceUpscalerText)(int32_t kind);                        /* what it is, or why it cannot be used */
typedef int32_t (*SwceUpscalerRun)(int32_t kind, const SwceUpscale *picture); /* 1: done (the work is on the queue); 0: not */
typedef void (*SwceUpscalerRest)(void);                                       /* waits for the chip and gives the memory back */

#ifdef __cplusplus
}
#endif
