# Credits

- **Samir Nuri**: [ps2-web-recomp](https://github.com/snuri00/ps2-web-recomp), the recompiler and the runtime this began with (MIT).
- **exoteric33**: [ps2-native-recomp](https://github.com/exoteric33/ps2-native-recomp), the native version this project is built on (MIT,
  commit `041bc89`; what was changed since is in `engine/`).
- **ElHecht**: the 16:9 patch for the game's camera.
- **jpd002**: the VLC tables of the film decoder come from [Play!](https://github.com/jpd002/Play-) (BSD 2-clause, notice in
  `engine/runtime/src/ipu/NOTICE`).
- **Claude** (Anthropic) and **Codex** (OpenAI) wrote much of the code and the patches, directed and tested by the project's owner.

In the ready-made zip, each under its own licence (the texts are in `licenses`, Python's is in its folder):
[llvm-mingw](https://github.com/mstorsjo/llvm-mingw) with [LLVM](https://llvm.org) and the [mingw-w64](https://www.mingw-w64.org) runtime,
[Python](https://www.python.org), [SDL2](https://www.libsdl.org), [wgpu-native](https://github.com/gfx-rs/wgpu-native) and the
[DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler). Of the compiler only the parts a game needs are there.
wgpu-native was changed a little (`graphics-library/`): its part [wgpu-hal](https://github.com/gfx-rs/wgpu) keeps translated shaders as files, it takes the graphics card's memory in smaller blocks, and three functions were added that the game does not use at the moment. The others are unchanged.

Samurai Warriors and Samurai Warriors: Xtreme Legends were made by Omega Force and published by Koei.

The program's pictures and letters are the games' own. They are read from your discs on your PC (`setup/art.py`); none are in the download.
