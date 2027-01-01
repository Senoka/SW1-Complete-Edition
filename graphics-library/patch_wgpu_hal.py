"""Lets the graphics library keep translated shaders (shader_store.rs). usage: patch_wgpu_hal.py <wgpu-native folder> <wgpu-hal 29.0.3 as cargo fetched it>
Copies wgpu-hal next to wgpu-native (folder wgpu-hal), changes it there, and tells cargo to use that one. Safe to run twice."""
import os
import shutil
import stat
import sys

native, original = sys.argv[1:3]
hal = os.path.join(os.path.dirname(os.path.abspath(native)), 'wgpu-hal')
if not os.path.exists(hal):
    shutil.copytree(original, hal)
    for folder, _, names in os.walk(hal):
        for n in names:
            os.chmod(os.path.join(folder, n), stat.S_IWRITE | stat.S_IREAD)


def edit(path, marker, pairs):
    s = open(path, encoding='utf-8', newline='').read().replace('\r\n', '\n')
    if marker in s:
        return print('already in', path)
    for old, new in pairs:
        if s.count(old) != 1:
            sys.exit('%s: expected once, found %d times: %s' % (path, s.count(old), old[:70]))
        s = s.replace(old, new)
    open(path, 'w', encoding='utf-8', newline='\n').write(s)
    print('patched', path)


shutil.copyfile(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'shader_store.rs'), os.path.join(hal, 'src/dx12/shader_store.rs'))
edit(os.path.join(hal, 'src/dx12/mod.rs'), 'mod shader_store;', [('mod shader_compilation;\n', 'mod shader_compilation;\nmod shader_store;\n')])
edit(os.path.join(hal, 'src/dx12/shader_compilation.rs'), 'shader_store', [
    ('''    ) -> Result<super::CompiledShader, crate::PipelineError> {
        match self {
            CompilerContainer::Fxc(CompilerFxc { fxc }) => compile_fxc(''', '''    ) -> Result<super::CompiledShader, crate::PipelineError> {
        let kind: &[u8] = match self {
            CompilerContainer::Fxc(..) => b"fxc",
            _ => b"dxc hv2018",
        };
        let debug = device
            .shared
            .private_caps
            .instance_flags
            .contains(wgt::InstanceFlags::DEBUG);
        let switches = [debug as u8, device.features.contains(wgt::Features::SHADER_F16) as u8];
        let kept = super::shader_store::path(&[
            kind,
            source.as_bytes(),
            raw_ep.as_bytes(),
            full_stage.as_bytes(),
            &switches,
        ]);
        if let Some(code) = kept.as_ref().and_then(super::shader_store::load) {
            return Ok(super::CompiledShader::Precompiled(code));
        }
        let made = self.translate(device, source, source_name, raw_ep, stage_bit, full_stage)?;
        if let Some(path) = &kept {
            let code = made.create_native_shader();
            super::shader_store::save(path, unsafe {
                core::slice::from_raw_parts(code.pShaderBytecode.cast(), code.BytecodeLength)
            });
        }
        Ok(made)
    }

    fn translate(
        &self,
        device: &super::Device,
        source: &str,
        source_name: Option<&CStr>,
        raw_ep: &str,
        stage_bit: wgt::ShaderStages,
        full_stage: &str,
    ) -> Result<super::CompiledShader, crate::PipelineError> {
        match self {
            CompilerContainer::Fxc(CompilerFxc { fxc }) => compile_fxc(''')])
cargo = os.path.join(native, 'Cargo.toml')
if '[patch.crates-io]' not in open(cargo).read():
    open(cargo, 'a', newline='\n').write('\n[patch.crates-io]\nwgpu-hal = { path = "../wgpu-hal" }\n')

# The blocks of the card's memory are small (patch_wgpu_native.py), those of the PC's own memory not quite as small, 16 to 64 MB (they had 64 to 128): what a picture sends, about 8 MB,
# goes through them, and with 2 to 8 MB each picture had to ask the system for new memory (a tenth of the time of a picture in a crowd). PS2_GPU_HOST_BLOCKS=<from>-<to> (MB) is for tests.
edit(os.path.join(hal, 'src/lib.rs'), 'PS2_GPU_HOST_BLOCKS', [
    ('''                let host_size = device_size.start / 2..device_size.end / 2;
''', '''                let told = std::env::var("PS2_GPU_HOST_BLOCKS").unwrap_or_default();
                let (from, to) = told
                    .split_once('-')
                    .and_then(|(a, b)| Some((a.parse::<u64>().ok()?, b.parse::<u64>().ok()?)))
                    .unwrap_or((16, 64));
                let host_size = from * MB..to * MB;
'''),
])
