# Credits

- **Samir Nuri**: [ps2-web-recomp](https://github.com/snuri00/ps2-web-recomp), the recompiler and the runtime this began with (MIT).
- **exoteric33**: [ps2-native-recomp](https://github.com/exoteric33/ps2-native-recomp), the native version this project is built on (MIT,
  commit `041bc89`; what was changed since is in `engine/`).
- **ElHecht**: the 16:9 patch for the game's camera.
- **jpd002**: the VLC tables of the film decoder come from [Play!](https://github.com/jpd002/Play-) (BSD 2-clause, notice in
  `engine/runtime/src/ipu/NOTICE`).
- **NVIDIA DLSS**: DLSS Super Resolution (the 4.5 model) comes from the [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS) 310.6.0.
  © NVIDIA Corporation. NVIDIA, NVIDIA GeForce RTX™, NVIDIA RTX™ and DLSS are trademarks of NVIDIA Corporation.
- **AMD FSR**: FSR Upscaling comes from the [AMD FSR SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) 2.3.0.
  Copyright (C) Advanced Micro Devices, Inc. AMD and FidelityFX are trademarks of Advanced Micro Devices, Inc.
- **Claude** (Anthropic) and **Codex** (OpenAI) wrote much of the code and the patches, directed and tested by the project's owner.

In the ready-made zip, each under its own licence (the texts are in `licenses`, Python's is in its folder):
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw) with [LLVM](https://llvm.org) and the [mingw-w64](https://www.mingw-w64.org) runtime,
[Python](https://www.python.org), [SDL2](https://www.libsdl.org), [wgpu-native](https://github.com/gfx-rs/wgpu-native) and the
[DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler). Of the compiler only the parts a game needs are there.
wgpu-native got three functions more (`upscaler/native-access.rs`), which give FSR and DLSS the graphics card's own objects, and its part [wgpu-hal](https://github.com/gfx-rs/wgpu) keeps translated shaders as files (`upscaler/shader_store.rs`); the others are unchanged.

Samurai Warriors and Samurai Warriors: Xtreme Legends were made by Omega Force and published by Koei.

The program's pictures are drawn by `program/art/paint.py`; nothing in them comes from the games.
