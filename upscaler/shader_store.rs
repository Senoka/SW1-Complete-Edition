//! Added for Samurai Warriors Complete Edition: translated shaders are kept as files, so that a shader is translated (HLSL to DXIL, by DXC or
//! FXC) once and not at every start. The folder is in the environment variable SWCE_SHADERS; without it everything is as before.
//!
//! A file is named by a fingerprint of all that goes into the translation: the text, the entry point, the target and the switches. It holds
//! a mark, the length and a sum over the rest, so a half-written or damaged file is not used but made again.

use alloc::{format, string::String, vec::Vec};
use std::path::PathBuf;

const MARK: &[u8; 8] = b"SWCESHD1";

fn fnv(mut h: u64, bytes: &[u8]) -> u64 {
    for &b in bytes {
        h = (h ^ u64::from(b)).wrapping_mul(0x0000_0100_0000_01B3);
        h ^= h >> 29;
    }
    h
}

pub(super) fn path(parts: &[&[u8]]) -> Option<PathBuf> {
    let folder = std::env::var_os("SWCE_SHADERS").filter(|f| !f.is_empty())?;
    let (mut a, mut b) = (0xCBF2_9CE4_8422_2325_u64, 0x9E37_79B9_7F4A_7C15_u64);
    for part in parts {
        let size = (part.len() as u64).to_le_bytes();
        a = fnv(fnv(a, &size), part);
        b = fnv(fnv(b, part), &size);
    }
    let name: String = format!("{a:016x}{b:016x}.dxil");
    Some(PathBuf::from(folder).join(name))
}

pub(super) fn load(path: &PathBuf) -> Option<Vec<u8>> {
    let all = std::fs::read(path).ok()?;
    let body = all.get(24..)?;
    let word = |at: usize| u64::from_le_bytes(all[at..at + 8].try_into().unwrap());
    if &all[..8] != MARK || word(8) != body.len() as u64 || word(16) != fnv(0, body) || body.is_empty() {
        return None;
    }
    Some(body.to_vec())
}

pub(super) fn save(path: &PathBuf, body: &[u8]) {
    let mut all = Vec::with_capacity(body.len() + 24);
    all.extend_from_slice(MARK);
    all.extend_from_slice(&(body.len() as u64).to_le_bytes());
    all.extend_from_slice(&fnv(0, body).to_le_bytes());
    all.extend_from_slice(body);
    // written beside and then renamed: another thread or program never sees half a file
    let beside = path.with_extension(format!("{}-{:?}", std::process::id(), std::thread::current().id()).replace(['(', ')'], ""));
    if let Some(folder) = path.parent() {
        let _ = std::fs::create_dir_all(folder);
    }
    if std::fs::write(&beside, &all).is_ok() && std::fs::rename(&beside, path).is_err() {
        let _ = std::fs::remove_file(&beside);
    }
}
