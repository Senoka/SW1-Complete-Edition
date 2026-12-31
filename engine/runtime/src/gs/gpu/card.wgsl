// The parts of the card's drawing program that are its own (card.inl puts them together with the functions of gs.wgsl: texture, colour, fog and
// edges are the painter's own code, so both draw the same). The card finds the pixels of a shape, tests and writes the depth and blends; nothing
// is sorted into tiles. From our Dynasty Warriors 4 project, without its texture filter and finer depth.
override SOFT: u32 = 0u;     // 1: only the pixels whose alpha test fails and that then give colour without depth (drawn after the others of their run)

var<private> card_c: vec4<i32>;
var<private> card_z: u32 = 0u;
var<private> card_hit: bool = false;
var<private> card_q: f32 = 0.0;

// The card tests the depth; the scissor is all that is left of gs.wgsl's early()
fn early(s: Setup, x: i32, y: i32, k: u32, zin: u32) -> bool {
    return !(x < s.scax0 || x > s.scax1 || y < s.scay0 || y > s.scay1);
}

struct CardCorner {
    @builtin(position) at: vec4<f32>,
    @location(0) @interpolate(flat) p: u32,
}

fn card_place(x: f32, y: f32, z: f32) -> vec4<f32> {
    return vec4<f32>(x / f32(prm(28u)) * 2.0 - 1.0, 1.0 - y / f32(prm(29u)) * 2.0, min(1.0, (z + 2.0) / 16777216.0), 1.0);
}

// A shape of which nothing is left within the game's scissor (its box ends before it begins): a menu that waits beside the screen, say. The
// painter puts it into no tile; here it would go through the card in its full size, with every sample thrown away again.
fn card_hidden(p: u32) -> bool {
    let lo = data[p + 2u];
    let hi = data[p + 3u];
    return (hi & 0xFFFFu) < (lo & 0xFFFFu) || (hi >> 16u) < (lo >> 16u);
}

// Six corners a shape. A triangle uses three: its samples lie at the top left of the card's (0.5 further on), and its corners stay exact. A sprite,
// and the half of an upright rectangle (shade_at decides such ones by the console's pixels), is its box; shade_at throws away what does not belong to it.
@vertex
fn vs_card(@builtin(vertex_index) i: u32) -> CardCorner {
    let p = prm(1u) + i / 6u * PRIM_WORDS;
    let n = i % 6u;
    var out: CardCorner;
    out.p = p;
    if (card_hidden(p)) {
        out.at = vec4<f32>(-2.0, -2.0, 0.5, 1.0);
        return out;
    }
    var x = array<f32, 3>(fat(p + 4u), fat(p + 6u), fat(p + 8u));
    var y = array<f32, 3>(fat(p + 5u), fat(p + 7u), fat(p + 9u));
    let flags = data[prm(2u) + data[p] * SETUP_WORDS];
    let upright = SCALE > 1u && (flags & F_TME) != 0u && fat(p + 25u) == 0.0 && fat(p + 26u) == 0.0 &&
        (y[0] == y[1] || y[1] == y[2] || y[2] == y[0]) && (x[0] == x[1] || x[1] == x[2] || x[2] == x[0]);
    if ((data[p + 1u] & 0xFFu) == 0u && !upright) {
        let c = select(n, 0u, n > 2u);
        out.at = card_place(x[c] * f32(SCALE) + 0.5, y[c] * f32(SCALE) + 0.5, f32(data[p + 24u]) + select(0.0, fat(p + 24u + c), c != 0u));
        return out;
    }
    let lo = data[p + 2u];
    let hi = data[p + 3u];
    let right = n == 1u || n == 2u || n == 4u;
    let low = n == 2u || n == 4u || n == 5u;
    if ((data[p + 1u] & 0xFFu) == 2u) {
        // A line (the rays of a musou): a narrow strip along it instead of its box, which can be as large as the picture. The console draws one pixel a step, the
        // nearest one, so a pixel reaches from half a one before the line to one and a half after it; shade_at finds the right ones in the strip.
        let one = vec2<f32>(x[0], y[0]);
        let two = vec2<f32>(x[1], y[1]);
        let way = two - one;
        let flat_ = abs(way.x) >= abs(way.y);
        let long_ = max(max(abs(way.x), abs(way.y)), 0.0625);
        let along = select(-2.0 / long_, 1.0 + 2.0 / long_, right);
        let beside = select(-1.0, 2.0, low);
        let at = one + way * along + select(vec2<f32>(beside, 0.0), vec2<f32>(0.0, beside), flat_);
        out.at = card_place(at.x * f32(SCALE), at.y * f32(SCALE), f32(data[p + 24u]));
        return out;
    }
    out.at = card_place(f32(select(lo & 0xFFFFu, (hi & 0xFFFFu) + 1u, right) * SCALE), f32(select(lo >> 16u, (hi >> 16u) + 1u, low) * SCALE), f32(data[p + 24u]));
    return out;
}

// ---- Triangles with a texture the card keeps as one of its own (card.inl, "The game's textures"). Everything a pixel needs comes from the corners.
@group(1) @binding(0) var card_smooth: sampler;
@group(1) @binding(1) var card_64: texture_2d_array<f32>;
@group(1) @binding(2) var card_128: texture_2d_array<f32>;
@group(1) @binding(3) var card_256: texture_2d_array<f32>;
@group(1) @binding(4) var card_512: texture_2d_array<f32>;
@group(1) @binding(5) var card_1024: texture_2d_array<f32>;

struct QuickCorner {
    @builtin(position) at: vec4<f32>,
    @location(0) @interpolate(linear) color: vec4<f32>,
    @location(1) @interpolate(linear) tex: vec4<f32>,
    @location(2) @interpolate(linear) z: f32,
    @location(3) @interpolate(flat) a: vec4<u32>,  // flags and alpha reference and fix, modes, fog colour, texture
    @location(4) @interpolate(flat) b: vec4<u32>,  // clamping across and down, scissor across and down
    @location(5) @interpolate(flat) mip: vec2<u32>,  // how a level is chosen (make_mip in gpu.cpp), 0: there is only one; what it is made of (exact_metal)
    @location(6) @interpolate(flat) own: vec4<f32>,  // the texels an upright rectangle keeps to: across from, to, down from, to
}

// A sprite the quick way: menus are made of them, many as large as the picture. Six corners. What shade_at (gs.wgsl) works out for every sample is worked out here at
// the corners instead: which samples it covers, where in its art each one is, and how far it may read. Upright, not turned round, its texels given as they are (F_FST).
const FLAT: u32 = 0x40000000u;  // the corners of these are counted from here on (card.inl, kCardFlat)
fn flat_corner(p: u32, n: u32) -> QuickCorner {
    var out: QuickCorner;
    if (card_hidden(p)) {
        out.at = vec4<f32>(-2.0, -2.0, 0.5, 1.0);
        return out;
    }
    let s = prm(2u) + data[p] * SETUP_WORDS;
    let flags = data[s];
    let size = f32(SCALE);
    let start = vec2<f32>(fat(p + 4u), fat(p + 5u));
    let span = vec2<f32>(fat(p + 6u), fat(p + 7u));
    let fine = vec2<bool>((data[p + 1u] & 0x4000u) != 0u, (data[p + 1u] & 0x8000u) != 0u);
    let a = vertex_tex(p, 0u);
    let b = vertex_tex(p, 1u);
    let texels = abs(b.xy - a.xy) / 16.0;
    let textured = (flags & F_TME) != 0u;
    let shrunk = vec2<bool>(textured && texels.x > span.x * 1.02 && texels.x > 1.0, textured && texels.y > span.y * 1.02 && texels.y > 1.0);
    let both = vec2<bool>(fine.x && shrunk.x, fine.y && shrunk.y);
    // the samples it covers, within its box
    let first = select(ceil(start) * size, ceil(start * size), fine);
    let end = select(ceil(start + span) * size, ceil((start + span) * size), fine);
    let lo = data[p + 2u];
    let hi = data[p + 3u];
    let box_lo = vec2<f32>(f32(lo & 0xFFFFu), f32(lo >> 16u)) * size;
    let box_hi = vec2<f32>(f32((hi & 0xFFFFu) + 1u), f32((hi >> 16u) + 1u)) * size;
    let right = n == 1u || n == 2u || n == 4u;
    let low = n == 2u || n == 4u || n == 5u;
    let from_ = max(first, box_lo);
    let to_ = min(end, box_hi);
    if (any(from_ >= to_)) {
        // Nothing of it is left. FPS UNLOCK gives a sprite that has gone out of the picture the box of one dot far away (gpu/tape.inl): from there back to the
        // sprite's own end it would fill the screen (life bars and names of people beside the picture, 1.3.4 and 1.3.5).
        out.at = vec4<f32>(-2.0, -2.0, 0.5, 1.0);
        return out;
    }
    let at = select(from_, to_, vec2<bool>(right, low));
    // how far along the sprite this place is, and how far a sample may be
    let half_texel = 0.5 / max(texels, vec2<f32>(0.000001));
    let there = select((at / size - 0.5 - start) / span, (at / size - start) / span - half_texel, both);
    var least = vec2<f32>(-1000000.0);
    var most = vec2<f32>(1000000.0);
    if (SCALE > 1u) {
        least = select((ceil(start) - start) / span, vec2<f32>(0.0), both);
        most = select((max(ceil(start), ceil(start + span) - 1.0) - start) / span, vec2<f32>(1000000.0), both);
    }
    most = select(most, min(most, 1.0 - 2.0 * half_texel), shrunk);
    let u = a.xy + (b.xy - a.xy) * least;
    let v = a.xy + (b.xy - a.xy) * most;
    let z = f32(data[p + 24u]);
    out.at = card_place(at.x, at.y, z);
    out.color = vertex_attr(p, 1u);
    out.tex = vec4<f32>(a.xy + (b.xy - a.xy) * there, b.z, b.w);
    out.z = z;
    out.a = vec4<u32>((flags & 0xFFFFu) | (data[s + 8u] << 16u) | (data[s + 9u] << 24u), data[s + 7u], data[s + 21u], data[prm(26u) + data[p]]);
    out.b = vec4<u32>(data[s + 18u], data[s + 19u], data[s + 10u], data[s + 11u]);
    // one texel to one pixel of the console: drawn sharp (shade_at, sharp_sprite)
    let same = abs(texels - span) <= span * 0.02;
    out.mip = vec2<u32>(0u, select(0u, 0x100u, SCALE > 1u && same.x && same.y));
    out.own = vec4<f32>(min(u.x, v.x), max(u.x, v.x), min(u.y, v.y), max(u.y, v.y)) / 16.0;
    return out;
}

@vertex
fn vs_quick(@builtin(vertex_index) i: u32) -> QuickCorner {  // (three corners a shape)
    if (i >= FLAT) {
        return flat_corner(prm(1u) + (i - FLAT) / 6u * PRIM_WORDS, (i - FLAT) % 6u);
    }
    let p = prm(1u) + i / 3u * PRIM_WORDS;
    let c = i % 3u;
    let s = prm(2u) + data[p] * SETUP_WORDS;
    if (card_hidden(p)) {
        var none: QuickCorner;
        none.at = vec4<f32>(-2.0, -2.0, 0.5, 1.0);
        return none;
    }
    let z = f32(data[p + 24u]) + select(0.0, fat(p + 24u + c), c != 0u);
    var out: QuickCorner;
    out.at = card_place(fat(p + 4u + c * 2u) * f32(SCALE) + 0.5, fat(p + 5u + c * 2u) * f32(SCALE) + 0.5, z);
    out.color = vertex_attr(p, c);
    out.tex = vertex_tex(p, c);
    out.z = z;
    out.a = vec4<u32>((data[s] & 0xFFFFu) | (data[s + 8u] << 16u) | (data[s + 9u] << 24u), data[s + 7u], data[s + 21u], data[prm(26u) + data[p]]);
    out.b = vec4<u32>(data[s + 18u], data[s + 19u], data[s + 10u], data[s + 11u]);
    out.mip = vec2<u32>(0u, (data[p + 1u] >> 16u) & 7u);
    if (prm(9u) != 0xFFFFFFFFu) {
        out.mip.x = data[prm(9u) + data[p] * MIP_WORDS];
    }
    out.own = vec4<f32>(-1e9, 1e9, -1e9, 1e9);
    // The half of an upright rectangle at one depth, a piece of a flat picture: shade_at (gs.wgsl) says why it is drawn by the console's whole pixels and
    // reads nothing beside its own texels. Here the same is done at the corners: they go to the whole pixels, and what they carry goes along.
    var x = array<f32, 3>(fat(p + 4u), fat(p + 6u), fat(p + 8u));
    var y = array<f32, 3>(fat(p + 5u), fat(p + 7u), fat(p + 9u));
    let flags = data[s];
    if (SCALE > 1u && (data[p + 1u] & 0x2000u) == 0u && (flags & F_TME) != 0u && fat(p + 25u) == 0.0 && fat(p + 26u) == 0.0 &&
        (y[0] == y[1] || y[1] == y[2] || y[2] == y[0]) && (x[0] == x[1] || x[1] == x[2] || x[2] == x[0])) {
        let inv = fat(p + 10u);
        let v0 = vertex_tex(p, 0u);
        let v1 = vertex_tex(p, 1u);
        let v2 = vertex_tex(p, 2u);
        let right = ((y[1] - y[2]) * v0 + (y[2] - y[0]) * v1 + (y[0] - y[1]) * v2) * inv;
        let down = ((x[2] - x[1]) * v0 + (x[0] - x[2]) * v1 + (x[1] - x[0]) * v2) * inv;
        let c0 = vertex_attr(p, 0u);
        let c1 = vertex_attr(p, 1u);
        let c2 = vertex_attr(p, 2u);
        let whole = vec2<f32>(ceil(x[c]), ceil(y[c]));
        let place = whole - vec2<f32>(x[c], y[c]) - 0.5 / f32(SCALE);  // (a sample is worked out at its top left)
        out.at = card_place(whole.x * f32(SCALE), whole.y * f32(SCALE), z);
        out.tex = out.tex + right * place.x + down * place.y;
        out.color = out.color + ((y[1] - y[2]) * c0 + (y[2] - y[0]) * c1 + (y[0] - y[1]) * c2) * inv * place.x +
            ((x[2] - x[1]) * c0 + (x[0] - x[2]) * c1 + (x[1] - x[0]) * c2) * inv * place.y;
        if (EDGE_CLAMP) {
            var size = vec2<f32>(0.0625);
            if ((flags & F_FST) == 0u) {
                size = vec2<f32>(f32(1u << (data[s + 15u] & 0xFFu)), f32(1u << (data[s + 15u] >> 8u))) / select(v0.z, 1.0, v0.z == 0.0);
            }
            let ax = ceil(min(x[0], min(x[1], x[2])));
            let ay = ceil(min(y[0], min(y[1], y[2])));
            let wide = vec2<f32>(ax, max(ax, ceil(max(x[0], max(x[1], x[2]))) - 1.0)) - x[0];
            let high = vec2<f32>(ay, max(ay, ceil(max(y[0], max(y[1], y[2]))) - 1.0)) - y[0];
            let du = right.xy * size;
            let dv = down.xy * size;
            var a = v0.x * size.x + du.x * wide;
            var b = v0.y * size.y + dv.y * high;
            if (abs(du.y) >= 0.001 || abs(dv.x) >= 0.001) {  // a picture turned by a quarter: its texels run the other way
                a = v0.x * size.x + dv.x * high;
                b = v0.y * size.y + du.y * wide;
            }
            out.own = vec4<f32>(min(a.x, a.y), max(a.x, a.y), min(b.x, b.y), max(b.x, b.y));
        }
    }
    return out;
}

var<private> quick: vec4<u32>;  // texture, clamping across, down
var<private> quick_own: vec4<f32>;

fn quick_load(class_: u32, layer: u32, x: i32, y: i32) -> vec4<f32> {
    switch class_ {
        case 0u { return textureLoad(card_64, vec2<i32>(x, y), layer, 0); }
        case 1u { return textureLoad(card_128, vec2<i32>(x, y), layer, 0); }
        case 2u { return textureLoad(card_256, vec2<i32>(x, y), layer, 0); }
        case 3u { return textureLoad(card_512, vec2<i32>(x, y), layer, 0); }
        default { return textureLoad(card_1024, vec2<i32>(x, y), layer, 0); }
    }
}

// A texture of which a part repeats (soldiers): the card cannot go round within a part, so the four texels are found one by one
fn quick_part(s: Setup, at: vec2<f32>, class_: u32, layer: u32, mu: u32, mv: u32) -> u32 {
    let smooth_ = has(s, F_BILINEAR);
    let place = select(at, at - 0.5, smooth_);
    let first = floor(place);
    let x = wrap_coord(i32(first.x), 1 << s.tw, mu, quick.y & 0xFFFFu, quick.y >> 16u);
    let y = wrap_coord(i32(first.y), 1 << s.th, mv, quick.z & 0xFFFFu, quick.z >> 16u);
    if (!smooth_) {
        return pack4x8unorm(quick_load(class_, layer, x, y));
    }
    let x1 = wrap_coord(i32(first.x) + 1, 1 << s.tw, mu, quick.y & 0xFFFFu, quick.y >> 16u);
    let y1 = wrap_coord(i32(first.y) + 1, 1 << s.th, mv, quick.z & 0xFFFFu, quick.z >> 16u);
    let f = place - first;
    return pack4x8unorm(mix(mix(quick_load(class_, layer, x, y), quick_load(class_, layer, x1, y), f.x),
                            mix(quick_load(class_, layer, x, y1), quick_load(class_, layer, x1, y1), f.x), f.y));
}

// TEXTURE FILTER: how far a texture moves from this dot to the next, across and down, in texels (quick_pixel)
var<private> quick_across: vec2<f32>;
var<private> quick_down: vec2<f32>;

fn quick_read(class_: u32, layer: u32, uv: vec2<f32>, lod: f32) -> vec4<f32> {
    switch class_ {
        case 0u { return textureSampleLevel(card_64, card_smooth, uv, layer, lod); }
        case 1u { return textureSampleLevel(card_128, card_smooth, uv, layer, lod); }
        case 2u { return textureSampleLevel(card_256, card_smooth, uv, layer, lod); }
        case 3u { return textureSampleLevel(card_512, card_smooth, uv, layer, lod); }
        default { return textureSampleLevel(card_1024, card_smooth, uv, layer, lod); }
    }
}

// Ground seen at a flat angle: a dot covers a long, narrow piece of the texture. It is read several times along that piece, from a finer level than the
// console takes (which goes by the distance alone), and also twice across where a texture has no smaller level. low, high: the place is kept in between.
fn quick_filtered(s: Setup, class_: u32, layer: u32, at: vec2<f32>, size: f32, lod: f32, low: vec2<f32>, high: vec2<f32>) -> vec4<f32> {
    let a = length(quick_across);
    let b = length(quick_down);
    let far = max(a, b);
    let near = min(a, b);
    let along = select(quick_down, quick_across, a > b);
    let beside = select(quick_across, quick_down, a > b);
    let most = f32(prm(22u));
    if (!(far > 1.0) || far > 4096.0) {
        return quick_read(class_, layer, at / size, lod);
    }
    let n = clamp(ceil(far / max(near, 1.0)), 1.0, most);
    let level = min(lod, log2(max(max(near, far / n), 1.0)));
    let rows = select(1.0, 2.0, s.mip == 0u && near > 1.4);
    var sum = vec4<f32>(0.0);
    for (var j = 0.0; j < rows; j = j + 1.0) {
        for (var i = 0.0; i < n; i = i + 1.0) {
            let place = at + along * ((i + 0.5) / n - 0.5) + beside * ((j + 0.5) / rows - 0.5);
            sum = sum + quick_read(class_, layer, clamp(place, low, high) / size, level);
        }
    }
    return sum / (n * rows);
}

fn quick_texel(s: Setup, u_in: f32, v_in: f32, q: f32) -> u32 {
    let what = quick.x;
    let layer = what & 0x3FFu;
    let class_ = (what >> 10u) & 7u;
    let size = f32(64u << class_);
    var at = clamp(vec2<f32>(u_in, v_in), quick_own.xz, quick_own.yw);
    var smooth_ = has(s, F_BILINEAR);
    let mu = mode(s, 24u, 2u);
    let mv = mode(s, 26u, 2u);
    if (mu == 3u || mv == 3u) {
        return quick_part(s, at, class_, layer, mu, mv);
    }
    var lod = 0.0;
    if (s.mip != 0u) {
        let p = mip_pick(s, q);
        lod = f32(p.level) + p.frac;
        smooth_ = p.linear != 0u;
    }
    let step = exp2(ceil(lod));  // a texel of the smaller level that is read, in texels of the largest
    let whole = vec2<f32>(f32(1u << ((what >> 16u) & 15u)), f32(1u << ((what >> 20u) & 15u)));
    if (!smooth_) {
        at = (floor(at / step) + 0.5) * step;
    }
    if (mu == 1u) {
        at.x = clamp(at.x, 0.5 * step, max(whole.x - 0.5 * step, 0.5 * step));
    } else if (mu == 2u) {
        at.x = clamp(at.x, f32(quick.y & 0xFFFFu) + 0.5, f32(quick.y >> 16u) + 0.5);
    }
    if (mv == 1u) {
        at.y = clamp(at.y, 0.5 * step, max(whole.y - 0.5 * step, 0.5 * step));
    } else if (mv == 2u) {
        at.y = clamp(at.y, f32(quick.z & 0xFFFFu) + 0.5, f32(quick.z >> 16u) + 0.5);
    }
    if (prm(22u) != 0u && smooth_ && !has(s, F_FST)) {
        var low = vec2<f32>(-1e9);
        var high = vec2<f32>(1e9);
        if (mu == 1u) {
            low.x = 0.5 * step;
            high.x = max(whole.x - 0.5 * step, 0.5 * step);
        } else if (mu == 2u) {
            low.x = f32(quick.y & 0xFFFFu) + 0.5;
            high.x = f32(quick.y >> 16u) + 0.5;
        }
        if (mv == 1u) {
            low.y = 0.5 * step;
            high.y = max(whole.y - 0.5 * step, 0.5 * step);
        } else if (mv == 2u) {
            low.y = f32(quick.z & 0xFFFFu) + 0.5;
            high.y = f32(quick.z >> 16u) + 0.5;
        }
        return pack4x8unorm(quick_filtered(s, class_, layer, at, size, lod, low, high));
    }
    var c: vec4<f32>;
    if (SHARP != 0u && quick.w != 0u && smooth_) {  // (SHARP is not known to the corners)
        let place = at - 0.5;
        let f = fract(place);
        at = floor(place) + 0.5 + vec2<f32>(sharpen(f.x), sharpen(f.y));
    }
    let uv = at / size;
    switch class_ {
        case 0u { c = textureSampleLevel(card_64, card_smooth, uv, layer, lod); }
        case 1u { c = textureSampleLevel(card_128, card_smooth, uv, layer, lod); }
        case 2u { c = textureSampleLevel(card_256, card_smooth, uv, layer, lod); }
        case 3u { c = textureSampleLevel(card_512, card_smooth, uv, layer, lod); }
        default { c = textureSampleLevel(card_1024, card_smooth, uv, layer, lod); }
    }
    return pack4x8unorm(c);
}

struct CardPixel {
    @location(0) @blend_src(0) color: vec4<f32>,
    @location(0) @blend_src(1) under: vec4<f32>,
    @builtin(frag_depth) depth: f32,
}

// The pixel of a quick triangle: its colour in card_c, the set-up as far as anything after it needs it; card_hit false: none
fn quick_pixel(in: QuickCorner) -> Setup {
    var s: Setup;
    let texels = in.tex.xy / in.tex.z * vec2<f32>(f32(1u << ((in.a.w >> 16u) & 15u)), f32(1u << ((in.a.w >> 20u) & 15u)));
    quick_across = dpdx(texels);
    quick_down = dpdy(texels);
    s.flags = in.a.x & 0xFFFFu;
    s.aref = (in.a.x >> 16u) & 0xFFu;
    s.fix = in.a.x >> 24u;
    s.modes = in.a.y;
    s.fogcol = in.a.z;
    s.tw = (in.a.w >> 16u) & 15u;
    s.th = (in.a.w >> 20u) & 15u;
    s.zmax = prm(27u);
    s.mip = in.mip.x;
    quick = vec4<u32>(in.a.w, in.b.x, in.b.y, in.mip.y & 0x100u);
    quick_own = in.own;
    let x = u32(in.at.x) / SCALE;
    let y = u32(in.at.y) / SCALE;
    if (x < (in.b.z & 0xFFFFu) || x > (in.b.z >> 16u) || y < (in.b.w & 0xFFFFu) || y > (in.b.w >> 16u)) {
        return s;
    }
    // (a hair more before what the card interpolated is cut to whole numbers: a value that is the same at every corner must not become the one below)
    let c = clamp(in.color, vec4<f32>(0.0), vec4<f32>(255.0)) + 0.002;
    plot_quick(s, 0, 0, 0u, Attr(c.x, c.y, c.z, c.w, in.tex.x, in.tex.y, in.tex.z, in.tex.w + 0.002, 0u));
    return s;
}

fn quick_depth(z: f32) -> f32 {
    return floor(min(max(z + 0.002, 0.0), f32(prm(27u))));
}

@fragment
fn fs_quick(in: QuickCorner) -> CardPixel {
    let s = quick_pixel(in);
    if (!card_hit) {
        discard;
    }
    return card_blend(s, quick_depth(in.z));
}

fn exact_pixel(in: CardCorner) -> Setup {
    let sx = u32(in.at.x);
    let sy = u32(in.at.y);
    let x = i32(sx / SCALE);
    let y = i32(sy / SCALE);
    let si = data[in.p];
    if ((data[in.p + 1u] & 0xFFu) == 2u) {  // (a line's strip goes past its box, and that ends at the scissor)
        let lo = data[in.p + 2u];
        let hi = data[in.p + 3u];
        if (x < i32(lo & 0xFFFFu) || x > i32(hi & 0xFFFFu) || y < i32(lo >> 16u) || y > i32(hi >> 16u)) {
            var none: Setup;
            return none;
        }
    }
    var s = load_setup(prm(2u) + si * SETUP_WORDS);
    if (HAS_MIP && prm(9u) != 0xFFFFFFFFu) {
        s.mip_at = prm(9u) + si * MIP_WORDS;
        s.mip = data[s.mip_at];
    }
    shade_at(in.p, s, x, y, (sy % SCALE) * SCALE + sx % SCALE, f32(x) + f32(sx % SCALE) / f32(SCALE), f32(y) + f32(sy % SCALE) / f32(SCALE));
    return s;
}

@fragment
fn fs_card(in: CardCorner) -> CardPixel {
    let s = exact_pixel(in);
    if (!card_hit) {
        discard;
    }
    return card_blend(s, f32(card_z));
}

// ---- What the effects want to know of every sample (gs.wgsl, exact_depths): the shapes that wrote depth once more, against the depth they left behind
struct CardMark {
    @location(0) mark: u32,
    @builtin(frag_depth) depth: f32,
}

fn card_exact(s: Setup, z: f32, q: f32, metal: u32) -> u32 {
    if (prm(20u) == 2u) {
        return 0x80000000u | (metal << 28u) | u32(clamp(z, 0.0, 65535.9) * 4096.0);
    }
    if (has(s, F_TME) && !has(s, F_FST)) {
        return bitcast<u32>(max(q, 0.0));
    }
    return 0u;
}

@fragment
fn fs_quick_marks(in: QuickCorner) -> CardMark {
    let s = quick_pixel(in);
    if (!card_hit) {
        discard;
    }
    return CardMark(card_exact(s, in.z, in.tex.z, in.mip.y), quick_depth(in.z) / 16777216.0);
}

@fragment
fn fs_card_marks(in: CardCorner) -> CardMark {
    let s = exact_pixel(in);
    if (!card_hit) {
        discard;
    }
    return CardMark(card_exact(s, exact_fine, card_q, exact_metal), f32(card_z) / 16777216.0);
}

fn card_blend(s: Setup, depth: f32) -> CardPixel {
    // The console's sum is ((A - B) * C >> 7) + D, the card's: color (plus or minus) under * what is there. Where all or nothing of what is
    // there comes in, the whole number is made here, as the console does; for a share of it the card rounds to the nearest, and half a
    // step less makes that the number below.
    var c = vec3<f32>(card_c.xyz & vec3<i32>(255));
    var under = 0.0;
    if (has(s, F_ABE) && mode(s, 12u, 2u) != mode(s, 14u, 2u)) {
        let a = mode(s, 12u, 2u);
        let b = mode(s, 14u, 2u);
        let d = mode(s, 18u, 2u);
        let share = select(f32(card_c.w), f32(s.fix), mode(s, 16u, 2u) != 0u) / 128.0;
        if (mode(s, 16u, 2u) == 1u) {     // Cs * Ad + Cd, half of it (card_passes)
            c = max(c * 0.99609375 - 0.5, vec3<f32>(0.0));
            under = 1.0;
        } else if (a == 0u && b == 1u) {  // (Cs - Cd) * C + Cd
            c = c * share - 0.35;
            under = 1.0 - share;
        } else if (a == 1u && b == 0u) {  // (Cd - Cs) * C + Cs
            c = c * (1.0 - share) - 0.35;
            under = share;
        } else {
            under = select(0.0, 1.0, d == 1u);
            if (a == 2u) {                // Cd - Cs * C
                c = ceil(c * share);
            } else {                      // Cs * C, and that + Cd
                c = floor(c * share);
            }
        }
    }
    return CardPixel(vec4<f32>(c, f32(card_c.w & 255)) / 255.0, vec4<f32>(under), depth / 16777216.0);
}

struct CardLoaded {
    @location(0) color: vec4<f32>,
    @builtin(frag_depth) depth: f32,
}

@vertex
fn vs_card_load(@builtin(vertex_index) i: u32) -> @builtin(position) vec4<f32> {
    return vec4<f32>(select(-1.0, 3.0, i == 1u), select(-1.0, 3.0, i == 2u), 0.5, 1.0);
}

@fragment
fn fs_card_load(@builtin(position) at: vec4<f32>) -> CardLoaded {
    let sx = u32(at.x);
    let sy = u32(at.y);
    let k = (sy % SCALE) * SCALE + sx % SCALE;
    let c = load_at(addr(fmt_at(prm(2u) + 30u), sx / SCALE, sy / SCALE), k);
    let z = load_at(addr(fmt_at(prm(2u) + 35u), sx / SCALE, sy / SCALE), k);
    return CardLoaded(unpack4x8unorm(c), f32(z) / 16777216.0);
}
