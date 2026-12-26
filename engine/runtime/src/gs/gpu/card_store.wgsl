
// What the card drew goes back into the console's memory (card.inl; the rest of this program is gs.wgsl)
@group(1) @binding(0) var card_color: texture_2d<f32>;
@group(1) @binding(1) var card_depth: texture_depth_2d;

@compute @workgroup_size(8, 8)
fn card_store(@builtin(global_invocation_id) gid: vec3<u32>) {
    if (gid.x >= prm(14u) || gid.y >= prm(15u)) {
        return;
    }
    let sx = prm(12u) + gid.x;
    let sy = prm(13u) + gid.y;
    let s = load_setup(prm(2u));
    let k = (sy % SCALE) * SCALE + sx % SCALE;
    write_frame(s, addr(s.ff, sx / SCALE, sy / SCALE), k, pack4x8unorm(textureLoad(card_color, vec2<u32>(sx, sy), 0)), 0u);
    if (prm(10u) != 0u) {
        store(addr(s.zf, sx / SCALE, sy / SCALE), k, u32(textureLoad(card_depth, vec2<u32>(sx, sy), 0) * 16777216.0 + 0.5));
    }
}

// ... and what the effects want to know of each sample (what nothing was drawn on keeps what it has)
@group(1) @binding(2) var card_marks: texture_2d<u32>;

@compute @workgroup_size(8, 8)
fn card_store_marks(@builtin(global_invocation_id) gid: vec3<u32>) {
    let sx = prm(12u) + gid.x;
    let sy = prm(13u) + gid.y;
    if (gid.x >= prm(14u) || gid.y >= prm(15u) || sx >= prm(21u)) {
        return;
    }
    let mark = textureLoad(card_marks, vec2<u32>(sx, sy), 0).x;
    let at = sy * prm(21u) + sx;
    if (mark != 1u && at < arrayLength(&exact_depths)) {
        exact_depths[at] = mark;
    }
}
