"""usage: patch_wgpu_native.py <folder of wgpu-native v29.0.1.1>

Small blocks of the card's memory. By default the library takes it in blocks of 128 and then 256 MB, apart for buffers, textures and what is drawn into: hundreds of MB
that nobody uses, too much for a card with 2 GB. Now 4 to 16 MB; what is larger than a block gets a piece of its own size.
PS2_GPU_BLOCKS=<from>-<to> (MB) is for tests, PS2_GPU_BLOCKS=0 is the library's own way."""
import os
import sys

path = os.path.join(sys.argv[1], 'src', 'conv.rs')
text = open(path, encoding='utf-8', newline='').read()
ends = '\r\n' if '\r\n' in text else '\n'
text = text.replace('\r\n', '\n')
if 'fn memory_blocks()' in text:
    sys.exit(0)
PAIRS = [
    ("""#[inline]
pub(crate) unsafe fn map_device_descriptor<'a>(
""", """// Changed for Samurai Warriors Complete Edition (graphics-library/patch_wgpu_native.py)
fn memory_blocks() -> wgt::MemoryHints {
    const MB: u64 = 1024 * 1024;
    let told = std::env::var("PS2_GPU_BLOCKS").unwrap_or_default();
    if told == "0" {
        return wgt::MemoryHints::Performance;
    }
    let (from, to) = told
        .split_once('-')
        .and_then(|(a, b)| Some((a.parse::<u64>().ok()?, b.parse::<u64>().ok()?)))
        .unwrap_or((4, 16));
    wgt::MemoryHints::Manual {
        suballocated_device_memory_block_size: from * MB..to * MB,
    }
}

#[inline]
pub(crate) unsafe fn map_device_descriptor<'a>(
"""),
    ("""            // TODO(wgpu.h)
            memory_hints: Default::default(),
""", """            memory_hints: memory_blocks(),
"""),
]
for old, new in PAIRS:
    if text.count(old) != 1:
        sys.exit('patch_wgpu_native.py: another version of the library, found %d times: %s' % (text.count(old), old.splitlines()[1]))
    text = text.replace(old, new)
open(path, 'w', encoding='utf-8', newline='').write(text.replace('\n', ends))
print('src/conv.rs: small blocks of memory')
