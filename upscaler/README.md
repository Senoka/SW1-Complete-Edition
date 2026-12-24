# swce_upscaler.dll: DLSS and FSR

A small library with one C interface (`upscaler.h`) for NVIDIA DLSS and AMD FSR. The game loads it by hand (`engine/runtime/src/gs/gpu/upscaler_load.cpp`)
and goes on without it when it is not there. What the game gives it, and what becomes of the result, is in `engine/runtime/src/gs/gpu/upscale.inl`.

It is compiled apart from the engine because NVIDIA's library needs Microsoft's compiler. The makers' files are not in this repository:

- [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) 310.6.0: `include/*.h` and `lib/Windows_x86_64/x64/nvsdk_ngx_s.lib` in a folder `dlss`, and `lib/Windows_x86_64/rel/nvngx_dlss.dll`
- [AMD FSR SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) 2.3.0: `Kits/FidelityFX/api` and `Kits/FidelityFX/upscalers` in a folder `fsr`, and from
  `Kits/FidelityFX/signedbin` `amd_fidelityfx_loader_dx12.dll` and `amd_fidelityfx_upscaler_dx12.dll`

In a "x64 Native Tools" prompt:

    cl /std:c++20 /O2 /MT /EHsc /DNDEBUG /D_WINDOWS /I dlss /I fsr /LD upscaler.cpp /Fe:swce_upscaler.dll /link dlss\nvsdk_ngx_s.lib d3d12.lib dxgi.lib user32.lib advapi32.lib shell32.lib ole32.lib version.lib
    cl /std:c++20 /O2 /MT /EHsc /DNDEBUG /D_WINDOWS /I dlss /I fsr try.cpp /link d3d12.lib dxgi.lib dxguid.lib

`try.exe <folder of the DLLs>` draws a test pattern in the shapes of this game's pictures and says how near each upscaler comes to the pattern drawn at full size.

`native-access.rs` is added at the end of `src/lib.rs` of [wgpu-native](https://github.com/gfx-rs/wgpu-native) v29.0.1.1, which is then built with
`cargo build --release --target x86_64-pc-windows-gnullvm`: three functions that give the Direct3D 12 objects behind the library's own.
Before that, `patch_wgpu_hal.py <wgpu-native folder> <wgpu-hal 29.0.3>` lets it keep translated shaders as files (`shader_store.rs`). The ready-made ones for the zip go
into `engine/third_party/shaders`: what `ps2run.exe --prepare-shaders` writes into the folder named by the environment variable `SWCE_SHADERS`, once for each `PS2_SCALE` 1 to 4.

For the ready-made zip the four DLLs go into `engine/third_party/upscaler`, and the library into `engine/third_party/wgpu-native/lib`.
