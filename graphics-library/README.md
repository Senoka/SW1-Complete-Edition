# The graphics library

The game draws with [wgpu-native](https://github.com/gfx-rs/wgpu-native) v29.0.1.1, changed a little:

- `patch_wgpu_hal.py <wgpu-native folder> <wgpu-hal 29.0.3>` lets it keep translated shaders as files (`shader_store.rs`), so that no start of the game has to translate them again.
- `native-access.rs` is added at the end of its `src/lib.rs`: three functions that give the Direct3D 12 objects behind the library's own. The game does not use them at the
  moment (versions 1.1 to 1.2.4 did, for DLSS and FSR).

Then it is built with `cargo build --release --target x86_64-pc-windows-gnullvm`, and the library goes into `engine/third_party/wgpu-native/lib`.

The ready-made shaders for the zip go into `engine/third_party/shaders`: what `ps2run.exe --prepare-shaders` writes into the folder named by the environment variable
`SWCE_SHADERS`, once for each `PS2_SCALE` 1 to 4.
