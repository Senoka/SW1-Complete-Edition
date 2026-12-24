// The effects of the second GRAPHICS page (ps2/effects.hpp), put on a battle's picture when the scenery, the
// people and the sparks are drawn and the HUD is not (fx.inl calls these in order; an effect that is off is
// left out). They have the picture, how far every pixel is and the game's camera, from which every pixel's
// place in the world follows, and the people's triangles for the shadows.
//
// How far: the z buffer has 16 bits only. While effects are on, the draw program (gs.wgsl, `exact`) also notes
// for each sample the 1 / w of a textured shape, or a person's z with its fraction; `fetch` takes that where it
// agrees with the z buffer. So walls and slopes are smooth enough to be lit.
//
// A field is 224 lines high, so a pixel is higher than wide: f(30).w times.

struct Fx {
    v: array<vec4<f32>, 48>,
}

@group(0) @binding(0) var<uniform> fx: Fx;
@group(0) @binding(1) var smooth_s: sampler;
@group(0) @binding(2) var t0: texture_2d<f32>;
@group(0) @binding(3) var t1: texture_2d<f32>;
@group(0) @binding(4) var t2: texture_2d<f32>;
@group(0) @binding(5) var dist_t: texture_2d<f32>;
@group(0) @binding(6) var shadow_t: texture_depth_2d;
@group(0) @binding(7) var shadow_s: sampler_comparison;
@group(0) @binding(8) var out16: texture_storage_2d<rgba16float, write>;
@group(0) @binding(9) var out8: texture_storage_2d<rgba8unorm, write>;
@group(0) @binding(10) var out32: texture_storage_2d<r32float, write>;

// fx.v, in fx.inl's order: 0-3 screen to world; 4-7 last frame's world to screen; 8 size and 1 / size;
// 9 samples a pixel, XYOFFSET, time; 10 depth: A, B, |forward|, skin and hair; 11 camera; 12 the light's way, shadow
// strength; 13-21 world to shadow map, three rows a cascade; 22 cascades, 1 / map size, softness, taps;
// 23 shade strength, its reach, its samples, far end of the shadows; 24 glow: strength, from; brightness (a
// power), metal; 25 focus: sharp up to, full from there, how much, its distance; 26 motion blur, haze, its height,
// sharpening; 27 the fog's colour, corners; 28 grain, colours, smooth edges, test; 29 the view's box; 30
// forward, a pixel's height by its width; 31 what the camera looks at (y: the ground there); 32 the cascades'
// reach; 33 pixels a unit of the world at depth 1, across and down, normals wanted; 34 lighting, the light's
// colour; 35 frame and z buffer: where, width, where, format; 36-38 world (from the camera) to screen x, y, w (36, 37 w: where the game's fog begins and ends);
// 39, 40 the screen's right and down in the world; 41 sun shafts, cloud shadows, wet ground, seconds;
// 42 weather: kind, count, size, the box it fills; 43 how far it has drifted (in boxes), colour fringe;
// 44 the box's middle, from the camera; 45 how far to the side the scene was drawn, in samples, and whether it is a new one;
// 46 the w that counts as nearest.
fn f(i: u32) -> vec4<f32> {
    return fx.v[i];
}

fn inside(id: vec2<u32>, size: vec2<u32>) -> bool {
    return id.x < size.x && id.y < size.y;
}

fn dist_at(p: vec2<i32>) -> f32 {
    return textureLoad(dist_t, clamp(p, vec2<i32>(f(29u).xy), vec2<i32>(f(29u).zw)), 0).x;
}

// How far a sample is, as the camera's w. (A person's is kept below zero.)
fn far_at(p: vec2<i32>) -> f32 {
    return abs(dist_at(p));
}

fn is_sky(w: f32) -> bool {
    return w > 150000.0;
}

// A pixel's place in the world, from the camera.
fn from_eye(p: vec2<f32>, w: f32) -> vec3<f32> {
    let x = p.x / f(9u).x + f(9u).y;
    let y = p.y / f(9u).x + f(9u).z;
    return w * (x * f(0u).xyz + y * f(1u).xyz + f(10u).x * f(2u).xyz + f(3u).xyz);
}

fn world_at(p: vec2<f32>, w: f32) -> vec3<f32> {
    return f(11u).xyz + from_eye(p, w);
}

// The other way: sample x, y and w of a place given from the camera.
fn on_screen(rel: vec3<f32>) -> vec3<f32> {
    let w = dot(f(38u).xyz, rel);
    let k = 1.0 / max(w, 1e-3);
    return vec3<f32>((vec2<f32>(dot(f(36u).xyz, rel), dot(f(37u).xyz, rel)) * k - f(9u).yz) * f(9u).x, w);
}

fn noise(p: vec2<f32>) -> f32 {
    return fract(52.9829189 * fract(dot(p, vec2<f32>(0.06711056, 0.00583715))));
}

fn hash(p: vec2<f32>) -> f32 {
    let q = fract(vec3<f32>(p.xyx) * 0.1031);
    let r = q + dot(q, q.yzx + 33.33);
    return fract((r.x + r.y) * r.z);
}

fn cloudy(p: vec2<f32>) -> f32 {
    let i = floor(p);
    let t = fract(p);
    let u = t * t * (3.0 - 2.0 * t);
    return mix(mix(hash(i), hash(i + vec2<f32>(1.0, 0.0)), u.x), mix(hash(i + vec2<f32>(0.0, 1.0)), hash(i + vec2<f32>(1.0, 1.0)), u.x), u.y);
}

fn luma(c: vec3<f32>) -> f32 {
    return dot(c, vec3<f32>(0.299, 0.587, 0.114));
}

// A place along the light: the same for everything one ray passes.
fn along_light(place: vec3<f32>) -> vec2<f32> {
    return place.xz - f(12u).xz * (place.y / f(12u).y);
}

// How much of the sun comes through the clouds there.
fn sun_through(place: vec3<f32>) -> f32 {
    let p = along_light(place) / 2600.0 + vec2<f32>(0.021, 0.013) * f(41u).w;
    return smoothstep(0.28, 0.62, cloudy(p) * 0.65 + cloudy(p * 2.7 + 11.3) * 0.35);
}

// --- out of the console's graphics memory and back

@group(1) @binding(0) var<storage, read_write> vram: array<u32>;
@group(1) @binding(1) var<storage, read> tables: array<u32>;
@group(1) @binding(2) var<storage, read_write> exact: array<u32>;

fn frame_word(x: u32, y: u32) -> u32 {
    let at = u32(f(35u).x) * 256u + (x / 64u + (y / 32u) * u32(f(35u).y)) * 8192u + tables[(y & 31u) * 64u + (x & 63u)];
    return (at & 0x3FFFFFu) >> 2u;
}

@compute @workgroup_size(8, 8)
fn fetch(@builtin(global_invocation_id) id: vec3<u32>) {
    let size = textureDimensions(out8);
    if (!inside(id.xy, size)) {
        return;
    }
    let scale = u32(f(9u).x);
    let x = id.x / scale;
    let y = id.y / scale;
    let k = (id.y % scale) * scale + id.x % scale;
    let c = vram[frame_word(x, y) * scale * scale + k];
    let format = u32(f(35u).w);
    var table = 2048u;
    var tall = 32u;
    if (format == 0x32u || format == 0x3Au) {
        table = select(12288u, 16384u, format == 0x3Au);
        tall = 64u;
    }
    let at = u32(f(35u).z) * 256u + (x / 64u + (y / tall) * u32(f(35u).y)) * 8192u + tables[table + (y % tall) * 64u + (x & 63u)];
    var z = vram[((at & 0x3FFFFFu) >> 2u) * scale * scale + k];
    if (tall == 64u) {
        z = (z >> ((at & 2u) * 8u)) & 0xFFFFu;
    } else if (format == 0x31u) {
        z = z & 0xFFFFFFu;
    }
    let A = f(10u).x;
    let B = f(10u).y;
    var w = B / (f32(z) + 0.5 - A);
    let e = exact[id.y * size.x + id.x];
    let q = bitcast<f32>(e & 0x7FFFFFFFu);
    var kind = 0.0;
    if (e >= 0x80000000u) {
        let fine = f32(e & 0x0FFFFFFFu) / 4096.0;
        if (abs(fine - f32(z) - 0.5) < 1.6) {
            w = -B / (fine + 0.5 - A);
            kind = f32((e >> 28u) & 7u) / 7.0;
        }
    } else if (e != 0u && abs(A + B * q - f32(z) - 0.5) < 1.6 + 0.002 * f32(z)) {
        w = 1.0 / q;
    }
    textureStore(out8, id.xy, vec4<f32>(unpack4x8unorm(c).rgb, kind));  // (alpha: what it is made of, for `light` and `skin`)
    textureStore(out32, id.xy, vec4<f32>(w, 0.0, 0.0, 0.0));
}

@compute @workgroup_size(8, 8)
fn put(@builtin(global_invocation_id) id: vec3<u32>) {
    let p = vec2<f32>(id.xy);
    if (any(p < f(29u).xy) || any(p > f(29u).zw)) {
        return;
    }
    let scale = u32(f(9u).x);
    let at = frame_word(id.x / scale, id.y / scale) * scale * scale + (id.y % scale) * scale + id.x % scale;
    let c = pack4x8unorm(vec4<f32>(textureLoad(t0, id.xy, 0).rgb, 0.0));
    vram[at] = (vram[at] & 0xFF000000u) | (c & 0xFFFFFFu);  // (the HUD is drawn by the alpha that is there)
}

// --- shadows: the people as the light sees them

@group(1) @binding(3) var<storage, read> casters: array<u32>;  // x | y << 16 in sixteenths of a pixel, z

@vertex
fn vs_shadow(@builtin(vertex_index) i: u32, @builtin(instance_index) cascade: u32) -> @builtin(position) vec4<f32> {
    let w = f(10u).y / (f32(casters[i * 2u + 1u]) + 0.5 - f(10u).x);
    let xy = casters[i * 2u];
    let on = vec2<f32>(f32(xy & 0xFFFFu), f32(xy >> 16u)) / 16.0 - f(9u).yz;  // (from_eye adds XYOFFSET again)
    let at = vec4<f32>(world_at(on * f(9u).x, w), 1.0);
    let row = 13u + cascade * 3u;
    return vec4<f32>(dot(f(row), at), dot(f(row + 1u), at), clamp(dot(f(row + 2u), at), 0.0, 1.0), 1.0);
}

fn golden(i: f32, n: f32, turn: f32) -> vec2<f32> {
    let a = i * 2.39996323 + turn;
    return vec2<f32>(cos(a), sin(a)) * sqrt((i + 0.5) / n);
}

// How much of the light reaches a place: 1 all of it.
fn light_at(place: vec3<f32>, normal: vec3<f32>, pixel: vec2<f32>) -> f32 {
    let n = u32(f(22u).x);
    let texel = f(22u).y;
    for (var c = 0u; c < n; c = c + 1u) {
        let row = 13u + c * 3u;
        let reach = f(32u)[c];
        // A step off the surface, by the size of a texel there: a surface must not shade itself.
        let p = vec4<f32>(place + normal * (1.0 + reach * texel * 2.5), 1.0);
        let at = vec3<f32>(dot(f(row), p), dot(f(row + 1u), p), dot(f(row + 2u), p));
        if (max(abs(at.x), abs(at.y)) > 0.96 || at.z > 0.999) {  // (deeper than this map reaches, as from a camera high up: the next one, or no shadow)
            continue;
        }
        let uv = vec2<f32>(at.x * 0.5 + 0.5, 0.5 - at.y * 0.5);
        let bias = 0.0006 + reach * 2.0e-7;
        let turn = noise(pixel) * 6.2831853;
        let taps = f(22u).w;
        var radius = f(22u).z * texel * 900.0 / reach;
        if (taps > 12.0) {
            // The further what casts it, the softer the shadow.
            var sum = 0.0;
            var count = 0.0;
            for (var i = 0.0; i < 8.0; i = i + 1.0) {
                let o = uv + golden(i, 8.0, turn) * radius * 3.0;
                let size = 1.0 / texel;
                let q = vec2<i32>(vec2<f32>((clamp(o.x, 0.001, 0.999) + f32(c)) * size, clamp(o.y, 0.001, 0.999) * size));
                let d = textureLoad(shadow_t, q, 0);
                if (d < at.z - bias) {
                    sum = sum + d;
                    count = count + 1.0;
                }
            }
            if (count == 0.0) {
                return 1.0;
            }
            radius = radius * clamp((at.z - sum / count) * 60.0, 0.35, 3.0);
        }
        var lit = 0.0;
        for (var i = 0.0; i < taps; i = i + 1.0) {
            let o = clamp(uv + golden(i, taps, turn) * radius, vec2<f32>(0.001), vec2<f32>(0.999));
            lit = lit + textureSampleCompareLevel(shadow_t, shadow_s, vec2<f32>((o.x + f32(c)) / f32(n), o.y), at.z - bias);
        }
        lit = lit / taps;
        if (c + 1u == n) {
            lit = mix(lit, 1.0, smoothstep(0.75, 0.96, max(abs(at.x), abs(at.y))));
        }
        return lit;
    }
    return 1.0;
}

// --- depth and normals at half size, and the shade where things meet

@compute @workgroup_size(8, 8)
fn prep(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let p = vec2<i32>(id.xy) * 2;
    let raw = dist_at(p);
    let w = abs(raw);
    // Far off, surfaces that lie on each other differ by a step of the console's coarse depths: a slope is only
    // to be had over a longer way there.
    var s = select(clamp(i32(5.0 * w * f(33u).x * f(9u).x / f(10u).y), 2, 14 * i32(f(9u).x)), 2, raw < 0.0);
    if (s > 2 && min(abs(far_at(p - vec2<i32>(s, 0)) - w), abs(far_at(p + vec2<i32>(s, 0)) - w)) > 0.03 * w) {
        s = 2;  // (a trunk or a post: narrower than that)
    }
    // The nearer neighbour on each side, so that an edge does not tilt what is beside it.
    let l = far_at(p - vec2<i32>(s, 0));
    let r = far_at(p + vec2<i32>(s, 0));
    let u = far_at(p - vec2<i32>(0, s));
    let d = far_at(p + vec2<i32>(0, s));
    let here = from_eye(vec2<f32>(p), w);
    var dx: vec3<f32>;
    var dy: vec3<f32>;
    if (abs(l - w) < abs(r - w)) {
        dx = here - from_eye(vec2<f32>(p - vec2<i32>(s, 0)), l);
    } else {
        dx = from_eye(vec2<f32>(p + vec2<i32>(s, 0)), r) - here;
    }
    if (abs(u - w) < abs(d - w)) {
        dy = here - from_eye(vec2<f32>(p - vec2<i32>(0, s)), u);
    } else {
        dy = from_eye(vec2<f32>(p + vec2<i32>(0, s)), d) - here;
    }
    var n = cross(dy, dx);
    let size = length(n);
    n = select(-f(30u).xyz, n / size, size > 1e-6);
    if (dot(n, here) > 0.0) {
        n = -n;
    }
    textureStore(out16, id.xy, vec4<f32>(n, w));
}

@compute @workgroup_size(8, 8)
fn shade(@builtin(global_invocation_id) id: vec3<u32>) {
    let size = textureDimensions(out16);
    if (!inside(id.xy, size)) {
        return;
    }
    let nd = textureLoad(t1, id.xy, 0);
    let p = vec2<i32>(id.xy) * 2;
    let w = far_at(p);
    if (is_sky(w) || w > 12000.0) {
        textureStore(out16, id.xy, vec4<f32>(1.0));
        return;
    }
    let here = from_eye(vec2<f32>(p), w);
    let reach = f(23u).y * (1.0 + w / 3000.0);  // (far off, only what is larger can be seen)
    let spread = f(33u).xy * f(9u).x * reach / w;
    let count = f(23u).z;
    let turn = noise(vec2<f32>(id.xy)) * 6.2831853;
    var sum = 0.0;
    for (var i = 0.0; i < count; i = i + 1.0) {
        let q = p + vec2<i32>(golden(i, count, turn) * max(spread, vec2<f32>(3.0, 3.0)));
        let v = from_eye(vec2<f32>(q), far_at(q)) - here;
        let d2 = dot(v, v);
        let near = max(1.0 - d2 / (reach * reach), 0.0);
        sum = sum + near * near * max(dot(v, nd.xyz) - 1.5 - w * 0.0015, 0.0) / (sqrt(d2) + 2.0);
    }
    let dark = clamp(sum * 3.2 / count, 0.0, 1.0);
    textureStore(out16, id.xy, vec4<f32>(1.0 - dark * (1.0 - smoothstep(7000.0, 12000.0, w)), 0.0, 0.0, 1.0));
}

fn blurred(id: vec2<u32>, step: vec2<i32>) -> f32 {
    let size = vec2<i32>(textureDimensions(t0));
    let p = vec2<i32>(id);
    let w = textureLoad(t1, p, 0).w;
    var sum = textureLoad(t0, p, 0).x;
    var weight = 1.0;
    for (var i = -3; i <= 3; i = i + 1) {
        if (i == 0) {
            continue;
        }
        let q = clamp(p + step * i, vec2<i32>(0), size - 1);
        let k = exp(-f32(i * i) * 0.14) * max(1.0 - abs(textureLoad(t1, q, 0).w - w) / (4.0 + w * 0.02), 0.0);
        sum = sum + textureLoad(t0, q, 0).x * k;
        weight = weight + k;
    }
    return sum / weight;
}

@compute @workgroup_size(8, 8)
fn blur_x(@builtin(global_invocation_id) id: vec3<u32>) {
    if (inside(id.xy, textureDimensions(out16))) {
        textureStore(out16, id.xy, vec4<f32>(blurred(id.xy, vec2<i32>(1, 0)), 0.0, 0.0, 1.0));
    }
}

@compute @workgroup_size(8, 8)
fn blur_y(@builtin(global_invocation_id) id: vec3<u32>) {
    if (inside(id.xy, textureDimensions(out16))) {
        textureStore(out16, id.xy, vec4<f32>(blurred(id.xy, vec2<i32>(0, 1)), 0.0, 0.0, 1.0));
    }
}

// The normals once more, smoother: people are made of flat pieces, and lit by the pixel each would show.
// t0 the normals. `apart`: how far apart the samples are.
fn smoother(id: vec2<u32>, apart: i32) -> vec4<f32> {
    let size = vec2<i32>(textureDimensions(t0));
    let p = vec2<i32>(id);
    let mid = textureLoad(t0, p, 0);
    var sum = mid.xyz;
    for (var y = -1; y <= 1; y = y + 1) {
        for (var x = -2; x <= 2; x = x + 1) {
            if (x == 0 && y == 0) {
                continue;
            }
            let s = textureLoad(t0, clamp(p + vec2<i32>(x, y) * apart, vec2<i32>(0), size - 1), 0);
            let near = max(1.0 - abs(s.w - mid.w) / (3.0 + mid.w * 0.012 * f32(apart)), 0.0);
            sum = sum + s.xyz * near * smoothstep(0.35, 0.8, dot(s.xyz, mid.xyz)) * select(0.55, 1.0, abs(x) < 2);
        }
    }
    return vec4<f32>(normalize(sum), mid.w);
}

@compute @workgroup_size(8, 8)
fn smooth_a(@builtin(global_invocation_id) id: vec3<u32>) {
    if (inside(id.xy, textureDimensions(out16))) {
        textureStore(out16, id.xy, smoother(id.xy, 1));
    }
}

@compute @workgroup_size(8, 8)
fn smooth_b(@builtin(global_invocation_id) id: vec3<u32>) {
    if (inside(id.xy, textureDimensions(out16))) {
        textureStore(out16, id.xy, smoother(id.xy, 3));
    }
}

// What the wet ground mirrors: a walk along the mirrored line of sight until it goes behind what is seen.
fn mirrored(rel: vec3<f32>, n: vec3<f32>, start: f32, sky: vec3<f32>) -> vec3<f32> {
    let way = reflect(normalize(rel), n);
    var t = 6.0 + length(rel) * 0.01;
    var pace = t * (0.6 + 0.8 * start);
    for (var i = 0; i < 26; i = i + 1) {
        t = t + pace;
        pace = pace * 1.17;
        let at = on_screen(rel + way * t);
        if (at.z < 10.0 || any(at.xy < f(29u).xy) || any(at.xy > f(29u).zw)) {
            break;
        }
        let there = far_at(vec2<i32>(at.xy));
        if (at.z > there + 2.0 && at.z < there + 20.0 + pace * 2.0) {
            let edge = min(min(at.x - f(29u).x, f(29u).z - at.x) / f(8u).x, at.y / f(8u).y - f(29u).y / f(8u).y) * 8.0;
            return mix(sky, textureLoad(t0, vec2<i32>(at.xy), 0).rgb, clamp(edge, 0.0, 1.0));
        }
    }
    return sky;
}

fn bright(p: vec2<i32>) -> f32 {
    return luma(textureLoad(t0, clamp(p, vec2<i32>(f(29u).xy), vec2<i32>(f(29u).zw)), 0).rgb);
}

// Metal (shiny: 1 bare steel or gold, 2/3 lacquered or riveted plates, 1/3 leather and cloth with metal in it). It mirrors the
// world round it: a sky of the battlefield's own colour, bright at the horizon, and dark ground; and the sun as a sharp spot.
// What is painted on it stays: dark seams mirror nothing, bright edges stand out, gold tints what it mirrors.
fn metal(c: vec3<f32>, pixel: vec4<f32>, shiny: f32, rel: vec3<f32>, flat_n: vec3<f32>, p: vec2<i32>, lit: f32, near: f32) -> vec3<f32> {
    let much = f(24u).w;
    let bare = smoothstep(0.7, 0.95, shiny);
    let k = select(select(0.40, 0.95, shiny > 0.5), 1.0, bare > 0.0) * near;
    let v = -normalize(rel);
    let s = max(i32(f(9u).x) / 2, 1);
    let dx = bright(p + vec2<i32>(s, 0)) - bright(p - vec2<i32>(s, 0));
    let dy = bright(p + vec2<i32>(0, s)) - bright(p - vec2<i32>(0, s));
    let n = normalize(flat_n - clamp(dx * 1.6, -0.35, 0.35) * f(39u).xyz - clamp(dy * 1.6, -0.35, 0.35) * f(40u).xyz);
    let way = reflect(-v, n);
    let up = -way.y;
    let grey = luma(pixel.rgb);
    let air = mix(vec3<f32>(luma(f(27u).rgb)), f(27u).rgb, 0.5) * 1.2 + vec3<f32>(0.13, 0.135, 0.145);
    var around = mix(air * vec3<f32>(0.16, 0.14, 0.12), air * mix(1.9, 0.75, clamp(up * 1.3, 0.0, 1.0)), smoothstep(-0.18, 0.12, up));
    if (much > 1.0) {
        around = mix(around, mirrored(rel, n, noise(vec2<f32>(p)), around), 0.5);
    }
    let edge = pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 4.0);
    let paint = clamp(pixel.rgb / max(grey, 0.02), vec3<f32>(0.0), vec3<f32>(2.2));
    let tint = mix(vec3<f32>(1.0), paint, mix(0.40, 0.8, bare));
    let seams = smoothstep(0.02, 0.30, grey) * (0.55 + 0.9 * grey);
    let mirror = mix(0.42 + 0.75 * edge, 1.15 + 0.50 * edge, bare) * seams;
    let h = max(dot(n, normalize(v - f(12u).xyz)), 0.0);
    let spot = (pow(h, 60.0) * 1.8 + pow(h, 12.0) * 0.30) * clamp(dot(flat_n, -f(12u).xyz) * 4.0, 0.0, 1.0) * lit * mix(0.8, 1.0, bare) * (0.25 + 0.75 * seams);
    let strong = select(0.75, 1.15, much > 1.0);
    let shine = (around * mix(0.6, 1.0, lit) * tint * mirror + f(34u).yzw * tint * spot) * strong;
    let shown = c * (1.0 - mix(0.22, 0.55, bare)) + shine / (1.0 + 0.55 * luma(shine));  // (a bright spot keeps what is painted under it)
    return mix(c, shown, k);
}

// Skin: light sinks in and comes out round the corner, reddened by the blood: the turn from light to shade is soft and red, thin
// edges against the sun shine through, and there is a faint wet sheen. (What is dark is a brow, a beard or an eye's rim: left alone.)
fn flesh(c: vec3<f32>, paint: vec3<f32>, rel: vec3<f32>, n: vec3<f32>, toward: f32, lit: f32, near: f32) -> vec3<f32> {
    let much = f(10u).w;
    let grey = luma(paint);
    let bare = smoothstep(0.05, 0.17, grey) * near;
    let v = -normalize(rel);
    let hard = 0.86 + 0.50 * smoothstep(-0.35, 0.95, toward);
    let round = 0.86 + 0.50 * smoothstep(vec3<f32>(-0.62, -0.42, -0.37), vec3<f32>(0.90, 0.95, 0.96), vec3<f32>(toward));
    var s = c * mix(vec3<f32>(1.0), round / hard, 0.6 + 0.4 * much);
    let turn = exp(-toward * toward * 9.0) * (0.3 + 0.7 * lit);
    s = s * (1.0 + turn * vec3<f32>(0.045, 0.004, -0.008) * much);
    let rim = 1.0 - clamp(dot(n, v), 0.0, 1.0);
    let behind = clamp(dot(v, f(12u).xyz) + 0.25, 0.0, 1.0);
    s = s + paint * vec3<f32>(1.0, 0.36, 0.20) * f(34u).yzw * rim * rim * behind * lit * 0.17 * much;
    let h = max(dot(n, normalize(v - f(12u).xyz)), 0.0);
    let sheen = (pow(h, 42.0) * 0.16 + pow(h, 9.0) * 0.07) * clamp(toward * 3.0 + 0.2, 0.0, 1.0) * lit + rim * rim * rim * 0.05;
    s = s + (f(34u).yzw * 0.7 + 0.3) * sheen * (0.4 + grey) * (0.55 + 0.35 * much);
    return mix(c, s, bare);
}

// Hair: the light runs across the strands in two bands, a white one and, a little lower, one of the hair's own colour.
fn strands(c: vec3<f32>, paint: vec3<f32>, rel: vec3<f32>, n: vec3<f32>, p: vec2<i32>, lit: f32, near: f32) -> vec3<f32> {
    let much = f(10u).w;
    let v = -normalize(rel);
    let down = vec3<f32>(0.0, 1.0, 0.0);
    let fine = max(i32(f(9u).x) / 2, 1);
    let rough = clamp((bright(p + vec2<i32>(fine, 0)) - bright(p - vec2<i32>(fine, 0))) * 2.5, -0.25, 0.25);
    let along = normalize(down - n * dot(down, n) + n * 0.02 + f(39u).xyz * rough);
    let half_way = normalize(v - f(12u).xyz);
    let a = dot(normalize(along + n * 0.10), half_way);
    let b = dot(normalize(along - n * 0.12), half_way);
    let first = pow(max(1.0 - a * a, 0.0), 48.0);
    let second = pow(max(1.0 - b * b, 0.0), 14.0);
    let seen = clamp(dot(n, -f(12u).xyz) * 1.6 + 0.45, 0.0, 1.0) * mix(0.25, 1.0, lit);
    let tone = paint / max(luma(paint), 0.03);
    let shine = (f(34u).yzw * first * 0.18 + clamp(tone, vec3<f32>(0.0), vec3<f32>(2.0)) * second * 0.08) * seen * (0.25 + 2.2 * luma(paint));
    let rim = pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 3.0) * clamp(0.5 - n.y * 0.5, 0.0, 1.0) * 0.06;
    return c + (shine * (0.6 + 0.5 * much) + rim * tone * luma(f(27u).rgb + 0.2)) * near;
}

// --- light: shadows, shade, light and haze on the picture (t0 the picture, t1 the shade, t2 normals)

@compute @workgroup_size(8, 8)
fn light(@builtin(global_invocation_id) id: vec3<u32>) {
    let size = textureDimensions(out16);
    if (!inside(id.xy, size)) {
        return;
    }
    let p = vec2<i32>(id.xy);
    let pixel = textureLoad(t0, p, 0);
    var c = pixel.rgb;
    let raw = dist_at(p);
    let w = abs(raw);
    let person = raw < 0.0;
    let kind = u32(pixel.a * 7.0 + 0.5);  // (metal.inl)
    let soft = person && f(10u).w > 0.0;
    let sky = is_sky(w);
    let rel = from_eye(vec2<f32>(p), w);
    let place = f(11u).xyz + rel;
    let away = w / f(10u).z;
    let uv = (vec2<f32>(p) + 0.5) * f(8u).zw;
    var n = vec3<f32>(0.0, -1.0, 0.0);
    if (!sky && f(33u).z > 0.0) {
        n = normalize(textureSampleLevel(t2, smooth_s, uv, 0.0).xyz + vec3<f32>(0.0, -0.001, 0.0));
    }
    let toward = dot(n, -f(12u).xyz);
    var lit = 1.0;
    if (!sky && f(12u).w > 0.0 && away < f(23u).w) {
        // What turns away from the light is in its own shadow already. Far off, people's shadows on
        // themselves are smaller than a pixel: only those on the ground stay.
        let facing = smoothstep(-0.05, 0.35, toward) * select(1.0, 1.0 - smoothstep(1400.0, 3000.0, away), person);
        if (facing > 0.0) {
            lit = 1.0 - facing * (1.0 - light_at(place, n, vec2<f32>(p)));
        }
    }
    if (!sky && f(41u).y > 0.0) {
        lit = lit * mix(1.0, sun_through(place), f(41u).y * (1.0 - smoothstep(9000.0, 26000.0, away)));
    }
    // What the sun does reach is a little brighter than before, or the whole picture would only get darker.
    if (!sky) {
        c = c * (1.0 + lit * (0.08 * f(34u).x + 0.24 * f(41u).y + select(0.0, 0.06, f(12u).w > 0.0)) * clamp(0.35 + toward, 0.0, 1.0));
    }
    if (lit < 1.0) {
        // (what is left in a shadow is the sky's light: a little bluer)
        let left = 1.0 - max(f(12u).w, 0.42) * select(1.0, 0.72, person);  // (crowds would go black)
        // (light that has sunk into skin comes out again past a shadow's edge, red the furthest)
        let reached = select(vec3<f32>(lit), pow(vec3<f32>(lit), vec3<f32>(0.80, 0.98, 1.04)), soft && kind == 4u);
        c = c * mix(left * vec3<f32>(0.94, 1.0, 1.10), vec3<f32>(1.0), reached);
    }
    let much = f(34u).x;
    if (!sky && much > 0.0) {
        var turned = toward;
        let near = 1.0 - smoothstep(1800.0, 5200.0, away);
        if (much > 1.0) {
            // The picture on a surface as its relief: brighter dots stand out.
            let s = max(i32(f(9u).x) / 2, 1);
            let dx = bright(p + vec2<i32>(s, 0)) - bright(p - vec2<i32>(s, 0));
            let dy = bright(p + vec2<i32>(0, s)) - bright(p - vec2<i32>(0, s));
            turned = turned + clamp((dx * dot(f(39u).xyz, f(12u).xyz) + dy * dot(f(40u).xyz, f(12u).xyz)) * 2.2, -0.35, 0.35) * near;
        }
        let v = -normalize(rel);
        if (person) {
            c = c * mix(1.0, 0.86 + 0.50 * smoothstep(-0.35, 0.95, turned), (0.5 + 0.4 * (much - 1.0)) * near);
            let edge = pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 3.0) * (0.35 + 0.65 * clamp(0.5 - n.y * 0.5, 0.0, 1.0)) * mix(0.4, 1.0, lit);
            c = c + (c * 1.1 + 0.03) * edge * (0.30 + 0.30 * much) * (f(34u).yzw * 0.6 + 0.4) * near;
            if (much > 1.0 && toward > 0.0) {
                let shine = pow(max(dot(n, normalize(v - f(12u).xyz)), 0.0), 26.0) * lit * near;
                c = c + f(34u).yzw * shine * (luma(pixel.rgb) * 0.95 + 0.02);
            }
        } else {
            let far = 1.0 - smoothstep(2500.0, 11000.0, away);
            c = c * mix(1.0, 0.80 + 0.40 * smoothstep(-0.25, 0.95, turned), 0.5 * much * far);
        }
        // sunlight is warm, what the sky lights is cool
        let sunny = clamp(toward, 0.0, 1.0) * lit;
        c = c * mix(vec3<f32>(1.0), mix(vec3<f32>(0.93, 0.99, 1.09), vec3<f32>(1.10, 1.04, 0.93), sunny), 0.45 * much * (1.0 - smoothstep(3500.0, 14000.0, away)));
    }
    if (person && f(24u).w > 0.0 && kind >= 1u && kind <= 3u) {
        c = metal(c, pixel, f32(kind) / 3.0, rel, n, p, lit, 1.0 - smoothstep(2600.0, 6500.0, away));
    }
    if (soft && kind == 4u) {
        c = flesh(c, pixel.rgb, rel, n, toward, lit, 1.0 - smoothstep(1600.0, 4200.0, away));
    } else if (soft && kind == 5u) {
        c = strands(c, pixel.rgb, rel, n, p, lit, 1.0 - smoothstep(1600.0, 4200.0, away));
    }
    if (f(23u).x > 0.0) {
        c = c * mix(1.0, textureSampleLevel(t1, smooth_s, uv, 0.0).x, f(23u).x * select(1.0, 0.65, person));
    }
    let mist = f(27u).rgb * 1.05 + vec3<f32>(0.02, 0.022, 0.026);
    if (!sky && !person && f(41u).z > 0.0 && n.y < -0.80 && away < 6000.0) {
        // Wet ground: darker, and a mirror the more, the flatter one looks at it; puddles here and there.
        let level = smoothstep(0.80, 0.95, -n.y) * (1.0 - smoothstep(3500.0, 6000.0, away));
        let pool = smoothstep(0.42, 0.66, cloudy(place.xz / 210.0) * 0.7 + cloudy(place.xz / 57.0) * 0.3);
        let wet = level * mix(0.35, 1.0, pool * smoothstep(0.5, 1.0, f(41u).z)) * f(41u).z;  // (puddles only when much is wanted)
        let wave = (vec2<f32>(cloudy(place.xz / 9.0), cloudy(place.zx / 9.0 + 7.7)) - 0.5) * mix(0.10, 0.025, pool);
        let up = normalize(vec3<f32>(wave.x, -1.0, wave.y));
        let glance = pow(1.0 - clamp(dot(up, -normalize(rel)), 0.0, 1.0), 4.0);
        c = c * (1.0 - 0.30 * wet);
        c = mix(c, mirrored(rel, up, noise(vec2<f32>(p)), mix(pixel.rgb, mist, 0.25)), clamp(wet * (0.10 + 0.90 * glance), 0.0, 0.65));
    }
    if (!sky) {
        // What the game hides in its fog stays hidden: light changes a thing only as far as it is still seen.
        c = mix(pixel.rgb, c, clamp((f(37u).w - away) / (f(37u).w - f(36u).w), 0.0, 1.0));
    }
    if (f(26u).y > 0.0) {
        // Mist: thicker near the ground (the world's y points down) and with every step of the way.
        let height = max((f(31u).y - place.y), 0.0);
        let low = select(exp(-height / f(26u).z), 0.35, sky);
        let thick = (1.0 - exp(-max(min(away, min(f(37u).w, 30000.0)) - 400.0, 0.0) * f(26u).y)) * mix(0.3, 1.0, low);
        c = mix(c, mist, clamp(thick, 0.0, 0.85));
    }
    if (f(28u).w > 0.0) {
        c = vec3<f32>(0.5 * (luma(c) + 0.02) / (luma(pixel.rgb) + 0.02));  // (PS2_FX_SHOW: only what this does)
        if (f(28u).w > 2.0) {
            c = pixel.rgb * 0.4 + array<vec3<f32>, 8>(vec3<f32>(0.0), vec3<f32>(0.0, 0.0, 0.6), vec3<f32>(0.0, 0.36, 0.6), vec3<f32>(0.6), vec3<f32>(0.7, 0.2, 0.0), vec3<f32>(0.0, 0.6, 0.0), vec3<f32>(0.0), vec3<f32>(0.0))[kind];  // (PS2_FX_SHOW=3: metal white, plates blue-green, leather blue, skin orange, hair green)
        } else if (f(28u).w > 1.0) {
            c = select(n * 0.5 + 0.5, vec3<f32>(0.0), sky);  // (PS2_FX_SHOW=2: which way everything faces)
        }
    }
    textureStore(out16, p, vec4<f32>(c, pixel.a));
}

// --- skin: what has sunk in spreads before it comes out, red the furthest (t0 the lit picture, a: what each pixel is made of)

@compute @workgroup_size(8, 8)
fn skin(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let p = vec2<i32>(id.xy);
    let mid = textureLoad(t0, p, 0);
    let w = far_at(p);
    let reach = f(33u).xy * f(9u).x * 1.9 / w;  // (in the world: a head is 25 high)
    if (u32(mid.a * 7.0 + 0.5) != 4u || dist_at(p) >= 0.0 || reach.x < 1.2) {
        textureStore(out16, p, mid);
        return;
    }
    var sum = mid.rgb;
    var weight = vec3<f32>(1.0);
    let turn = noise(vec2<f32>(p)) * 6.2831853;
    let grey = luma(mid.rgb);
    for (var i = 0.0; i < 18.0; i = i + 1.0) {
        let o = golden(i, 18.0, turn);
        let q = p + vec2<i32>(round(o * reach));
        let s = textureLoad(t0, clamp(q, vec2<i32>(f(29u).xy), vec2<i32>(f(29u).zw)), 0);
        if (u32(s.a * 7.0 + 0.5) != 4u) {
            continue;
        }
        // Not over an edge, nor out of a brow or an eye: the face keeps its lines.
        let same = max(1.0 - abs(far_at(q) - w) / (w * 0.004 + 3.0 * f(10u).z), 0.0) * (1.0 - smoothstep(0.10, 0.30, abs(luma(s.rgb) - grey)));
        let k = exp(-dot(o, o) * vec3<f32>(1.0, 3.4, 6.5)) * same;
        sum = sum + s.rgb * k;
        weight = weight + k;
    }
    textureStore(out16, p, vec4<f32>(mix(mid.rgb, sum / weight, vec3<f32>(0.85, 0.65, 0.55)), mid.a));
}

// --- sun shafts: light in the air, where the clouds or the trees let it through (half size)

@compute @workgroup_size(8, 8)
fn shafts(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let p = vec2<f32>(id.xy) * 2.0;
    let w = min(far_at(vec2<i32>(p)), 7000.0);
    let rel = from_eye(p, w);
    let toward = clamp(dot(normalize(rel), -f(12u).xyz) * 0.5 + 0.5, 0.0, 1.0);
    let start = noise(vec2<f32>(id.xy));
    var sum = 0.0;
    for (var i = 0.0; i < 18.0; i = i + 1.0) {
        let k = (i + start) / 18.0;
        let place = f(11u).xyz + rel * k * k;
        let q = along_light(place);
        let beam = cloudy(q / 170.0 + f(41u).w * 0.015) * 0.6 + cloudy(q / 71.0 - f(41u).w * 0.011) * 0.4;
        let low = clamp(1.0 - (f(31u).y - place.y) / 1500.0, 0.0, 1.0);
        sum = sum + smoothstep(0.55, 0.80, beam) * low * k * 2.0;
    }
    let thick = sum / 18.0 * (w / 7000.0 * 0.8 + 0.2) * smoothstep(120.0, 900.0, w);
    textureStore(out16, id.xy, vec4<f32>(thick * (0.35 + 1.3 * pow(toward, 3.0)) * f(41u).x, 0.0, 0.0, 1.0));
}

// --- weather: small things in the air, each at its own place in the world, drifting with the wind.
// kinds: 1 petals, 2 leaves, 3 dust, 4 fireflies, 5 rain, 6 snow

struct Flake {
    @builtin(position) at: vec4<f32>,
    @location(0) uv: vec2<f32>,
    @location(1) @interpolate(flat) w: f32,
    @location(2) @interpolate(flat) tint: vec4<f32>,  // a = 0: light that is added; else it covers
}

fn rand3(i: u32) -> vec3<f32> {
    var v = vec3<u32>(i * 1664525u + 1013904223u, i * 22695477u + 1u, i * 69069u + 362437u);
    v = v * 1664525u + 1013904223u;
    v.x = v.x + v.y * v.z;
    v.y = v.y + v.z * v.x;
    v.z = v.z + v.x * v.y;
    v = v ^ (v >> vec3<u32>(16u));
    v.x = v.x + v.y * v.z;
    v.y = v.y + v.z * v.x;
    v.z = v.z + v.x * v.y;
    return vec3<f32>(v >> vec3<u32>(8u)) / 16777216.0;
}

@vertex
fn vs_weather(@builtin(vertex_index) corner: u32, @builtin(instance_index) i: u32) -> Flake {
    var out: Flake;
    out.at = vec4<f32>(0.0, 0.0, 2.0, 1.0);
    let kind = u32(f(42u).x);
    let box = f(42u).w;
    let h = rand3(i);
    let g = rand3(i + 77777u);
    let time = f(41u).w;
    var sway = vec3<f32>(sin(time * (0.7 + g.x) + g.y * 6.28), 0.0, cos(time * (0.6 + g.z) + g.x * 6.28)) * 16.0;
    if (kind == 5u) {
        sway = vec3<f32>(0.0);
    }
    if (kind == 4u) {
        sway = vec3<f32>(sin(time * (0.3 + 0.4 * g.x) + g.y * 6.28), 0.5 * sin(time * 0.9 + g.z * 6.28), cos(time * (0.35 + 0.3 * g.z) + g.x * 6.28)) * 70.0;
    }
    // where it is in the box round the camera; the box's edge is where it comes in and leaves
    let middle = f(44u).xyz;
    var rel = (fract(h + f(43u).xyz - fract((f(11u).xyz + middle) / box)) - 0.5) * box + middle;
    if (kind == 4u) {
        rel.y = f(31u).y - f(11u).y - 10.0 - h.y * 190.0;  // fireflies keep near the ground
    }
    let edge = smoothstep(0.5, 0.40, max(abs(rel.x - middle.x), abs(rel.z - middle.z)) / box);
    let at = on_screen(rel + sway);
    if (at.z < 45.0) {
        return out;
    }
    let seen = edge * smoothstep(45.0, 130.0, at.z);
    let uv = array<vec2<f32>, 6>(vec2<f32>(-1.0, -1.0), vec2<f32>(1.0, -1.0), vec2<f32>(-1.0, 1.0), vec2<f32>(-1.0, 1.0), vec2<f32>(1.0, -1.0), vec2<f32>(1.0, 1.0))[corner % 6u];
    out.uv = uv;
    let size = f(42u).z * (0.65 + 0.7 * g.y);
    var off = uv * size;
    var tint = vec4<f32>(0.95, 0.97, 1.0, 0.90);
    switch kind {
        case 1u, 2u {  // thin and tumbling
            let turn = time * (0.8 + 1.7 * g.z) + g.x * 6.28;
            let thin = uv * vec2<f32>(size, size * (0.18 + 0.62 * abs(sin(time * (1.1 + g.x) + g.y * 6.28))));
            off = vec2<f32>(thin.x * cos(turn) - thin.y * sin(turn), thin.x * sin(turn) + thin.y * cos(turn));
            tint = vec4<f32>(mix(vec3<f32>(1.0, 0.66, 0.76), vec3<f32>(1.0, 0.86, 0.90), g.z), 0.92);
            if (kind == 2u) {
                tint = vec4<f32>(mix(vec3<f32>(0.62, 0.20, 0.07), vec3<f32>(0.80, 0.52, 0.13), g.z), 0.95);
            }
        }
        case 3u { tint = vec4<f32>(vec3<f32>(1.0, 0.90, 0.72) * 0.75 * (0.4 + 0.6 * abs(sin(time * 0.8 + g.x * 6.28))), 0.0); }
        case 4u { tint = vec4<f32>(vec3<f32>(0.85, 1.0, 0.36) * pow(max(sin(time * (0.9 + g.x) + g.y * 6.28), 0.0), 2.0) * 1.3, 0.0); }
        case 5u {  // a streak along its fall
            off = vec2<f32>(uv.x * 0.45 - uv.y * 2.2, uv.y * size);
            tint = vec4<f32>(0.66, 0.72, 0.80, 0.42);
        }
        default {}
    }
    var pixels = off * f(33u).xy * f(9u).x / at.z;
    if (kind >= 3u) {  // never thinner than half a pixel of the console's: it would twinkle
        let least = vec2<f32>(select(0.55, 0.18, kind == 5u), select(0.55 / max(f(30u).w, 0.1), 0.0, kind == 5u)) * f(9u).x;
        pixels = sign(pixels) * max(abs(pixels), least);
    }
    let spot = at.xy + pixels + 0.5;
    out.at = vec4<f32>(spot.x * f(8u).z * 2.0 - 1.0, 1.0 - spot.y * f(8u).w * 2.0, 0.5, 1.0);
    out.w = at.z;
    out.tint = vec4<f32>(tint.rgb * select(1.0, seen, tint.a == 0.0), tint.a * seen);
    return out;
}

@fragment
fn fs_weather(in: Flake) -> @location(0) vec4<f32> {
    if (in.w > far_at(vec2<i32>(in.at.xy)) || any(in.at.xy < f(29u).xy) || any(in.at.xy > f(29u).zw + 1.0)) {
        discard;
    }
    let kind = u32(f(42u).x);
    let r2 = dot(in.uv, in.uv);
    var a = 0.0;
    var shade = 1.0;
    if (kind <= 2u) {
        // a pointed oval with a rib
        let wide = 1.0 - in.uv.x * in.uv.x;
        a = 1.0 - smoothstep(0.75, 1.0, abs(in.uv.y) / max(wide, 0.01));
        shade = 0.78 + 0.3 * smoothstep(-1.0, 1.0, in.uv.x) - 0.12 * (1.0 - smoothstep(0.0, 0.12, abs(in.uv.y)));
    } else if (kind == 5u) {
        a = (1.0 - abs(in.uv.x)) * (1.0 - in.uv.y * in.uv.y);
    } else if (kind == 4u) {
        a = (exp(-r2 * 5.0) * 0.6 + 1.0 - smoothstep(0.02, 0.10, r2)) * (1.0 - smoothstep(0.6, 1.0, r2));
    } else {
        a = 1.0 - smoothstep(0.1, 1.0, r2);
    }
    let covers = in.tint.a > 0.0;
    return vec4<f32>(in.tint.rgb * shade * a * select(1.0, in.tint.a, covers), in.tint.a * a);
}

// --- motion blur: along the way each pixel has come since the last frame, as the camera moved

@compute @workgroup_size(8, 8)
fn motion(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let p = vec2<i32>(id.xy);
    let first = textureLoad(t0, p, 0);
    let w = far_at(p);
    let at = vec4<f32>(world_at(vec2<f32>(p), w), 1.0);
    let before = at.x * f(4u) + at.y * f(5u) + at.z * f(6u) + f(7u);
    var trail = vec2<f32>(0.0);
    if (before.w > 1.0) {
        trail = (vec2<f32>(p) - (before.xy / before.w - f(9u).yz) * f(9u).x) * f(26u).x;
    }
    let most = f(8u).y * 0.05;
    let far = length(trail);
    trail = trail * min(1.0, most / max(far, 1e-3));
    if (far < 1.0) {
        textureStore(out16, p, first);
        return;
    }
    // The player is what the eye follows: what is nearer than a little behind them stays sharp.
    let keep = 1.0 - smoothstep(0.75, 1.5, w / max(f(25u).w, 1.0));
    var sum = first.rgb;
    let start = noise(vec2<f32>(p)) - 0.5;
    for (var i = 1.0; i <= 8.0; i = i + 1.0) {
        let q = (vec2<f32>(p) + 0.5 - trail * ((i + start) / 8.0) * (1.0 - keep * 0.85)) * f(8u).zw;
        sum = sum + textureSampleLevel(t0, smooth_s, q, 0.0).rgb;
    }
    textureStore(out16, p, vec4<f32>(sum / 9.0, first.a));
}

// --- far blur

fn unsharp(w: f32) -> f32 {
    return max(smoothstep(0.0, 1.0, (w - f(25u).x) / f(25u).y), 1.0 - smoothstep(0.22, 0.42, w / f(25u).w));
}

@compute @workgroup_size(8, 8)
fn blur_down(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let p = vec2<i32>(id.xy) * 2;
    let uv = (vec2<f32>(p) + 1.0) * f(8u).zw;
    textureStore(out16, id.xy, vec4<f32>(textureSampleLevel(t0, smooth_s, uv, 0.0).rgb, unsharp(far_at(p))));
}

@compute @workgroup_size(8, 8)
fn blur_disc(@builtin(global_invocation_id) id: vec3<u32>) {
    let size = vec2<f32>(textureDimensions(out16));
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let uv = (vec2<f32>(id.xy) + 0.5) / size;
    let mid = textureLoad(t0, id.xy, 0);
    let radius = vec2<f32>(f(30u).w, 1.0) / size * f(25u).z * f(8u).y * 0.5;
    var sum = mid.rgb;
    var weight = 1.0;
    let turn = noise(vec2<f32>(id.xy)) * 6.2831853;
    for (var i = 0.0; i < 28.0; i = i + 1.0) {
        let o = golden(i, 28.0, turn);
        let s = textureSampleLevel(t0, smooth_s, uv + o * radius * max(mid.a, 0.05), 0.0);
        // What is sharp does not run into what is not.
        let top = max(max(s.r, s.g), s.b);
        let k = smoothstep(0.0, 0.25, s.a) * (1.0 + 5.0 * top * top * top);  // (a bright spot becomes a disc, not a smear)
        sum = sum + s.rgb * k;
        weight = weight + k;
    }
    textureStore(out16, id.xy, vec4<f32>(sum / weight, mid.a));
}

@compute @workgroup_size(8, 8)
fn blur_mix(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let p = vec2<i32>(id.xy);
    let sharp = textureLoad(t0, p, 0);
    let soft = textureSampleLevel(t1, smooth_s, (vec2<f32>(p) + 0.5) * f(8u).zw, 0.0).rgb;
    textureStore(out16, p, vec4<f32>(mix(sharp.rgb, soft, clamp(unsharp(far_at(p)) * 2.0, 0.0, 1.0)), sharp.a));
}

// --- glow

fn box_down(uv: vec2<f32>, texel: vec2<f32>) -> vec3<f32> {
    return (textureSampleLevel(t0, smooth_s, uv + texel * vec2<f32>(-1.0, -1.0), 0.0).rgb + textureSampleLevel(t0, smooth_s, uv + texel * vec2<f32>(1.0, -1.0), 0.0).rgb +
            textureSampleLevel(t0, smooth_s, uv + texel * vec2<f32>(-1.0, 1.0), 0.0).rgb + textureSampleLevel(t0, smooth_s, uv + texel * vec2<f32>(1.0, 1.0), 0.0).rgb) * 0.25;
}

@compute @workgroup_size(8, 8)
fn glow_first(@builtin(global_invocation_id) id: vec3<u32>) {
    let size = textureDimensions(out16);
    if (!inside(id.xy, size)) {
        return;
    }
    let c = box_down((vec2<f32>(id.xy) + 0.5) / vec2<f32>(size), 0.5 / vec2<f32>(textureDimensions(t0)));
    let top = max(max(c.r, c.g), c.b);
    let over = max(top - f(24u).y, 0.0);
    textureStore(out16, id.xy, vec4<f32>(c * (over * over / (over + 0.15)) / max(top, 1e-3), 1.0));
}

@compute @workgroup_size(8, 8)
fn glow_down(@builtin(global_invocation_id) id: vec3<u32>) {
    let size = textureDimensions(out16);
    if (inside(id.xy, size)) {
        textureStore(out16, id.xy, vec4<f32>(box_down((vec2<f32>(id.xy) + 0.5) / vec2<f32>(size), 1.0 / vec2<f32>(textureDimensions(t0))), 1.0));
    }
}

// t0 the smaller, already added up; t1 the one of this size.
@compute @workgroup_size(8, 8)
fn glow_up(@builtin(global_invocation_id) id: vec3<u32>) {
    let size = textureDimensions(out16);
    if (inside(id.xy, size)) {
        let low = box_down((vec2<f32>(id.xy) + 0.5) / vec2<f32>(size), 0.75 / vec2<f32>(textureDimensions(t0)));
        textureStore(out16, id.xy, vec4<f32>(textureLoad(t1, id.xy, 0).rgb + low * 0.85, 1.0));
    }
}

// --- colours, corners (t1 the glow, t2 the sun shafts)

fn graded(c0: vec3<f32>) -> vec3<f32> {
    var c = c0;
    let grey = luma(c);
    switch u32(f(28u).y) {
        case 1u {  // vivid
            c = mix(vec3<f32>(grey), c, 1.34);
            c = max(c, vec3<f32>(0.0));
            c = mix(c, c * c * (3.0 - 2.0 * c), 0.35) + 0.12 * c * (1.0 - c);  // (deeper, but not darker)
        }
        case 2u {  // warm
            c = mix(vec3<f32>(grey), c, 1.12) * vec3<f32>(1.10, 1.01, 0.86);
        }
        case 3u {  // cold
            c = mix(vec3<f32>(grey), c, 1.05) * vec3<f32>(0.88, 0.99, 1.14);
        }
        case 4u {  // film: blue-green shadows, orange lights, soft ends
            c = mix(vec3<f32>(grey), c, 0.95);
            c = c * mix(vec3<f32>(0.86, 1.00, 1.12), vec3<f32>(1.12, 1.02, 0.88), smoothstep(0.12, 0.7, grey));
            c = mix(c, c * c * (3.0 - 2.0 * c), 0.55) * 0.97 + 0.012;
        }
        case 5u {  // ink: faded, hard, on yellowed paper
            c = mix(vec3<f32>(grey), c, 0.42);
            c = mix(c, c * c * (3.0 - 2.0 * c), 0.8) * vec3<f32>(1.08, 1.03, 0.92);
        }
        case 6u {  // black and white
            let g = mix(grey, grey * grey * (3.0 - 2.0 * grey), 0.6);
            c = vec3<f32>(g * 1.05);
        }
        default {}
    }
    return c;
}

@compute @workgroup_size(8, 8)
fn grade(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out8))) {
        return;
    }
    let p = vec2<i32>(id.xy);
    let pixel = textureLoad(t0, p, 0);
    let uv = (vec2<f32>(p) + 0.5) * f(8u).zw;
    var c = max(pixel.rgb, vec3<f32>(0.0));
    if (f(43u).w > 0.0) {
        // a lens bends red and blue a little differently, the more the further from the middle
        let off = (uv - 0.5) * dot(uv - 0.5, uv - 0.5) * f(43u).w;
        c.r = textureSampleLevel(t0, smooth_s, uv - off, 0.0).r;
        c.b = textureSampleLevel(t0, smooth_s, uv + off, 0.0).b;
    }
    if (f(41u).x > 0.0) {
        let beam = textureSampleLevel(t2, smooth_s, uv, 0.0).x * f(34u).yzw;
        c = c + beam * (1.0 - min(c, vec3<f32>(1.0)) * 0.7);
    }
    if (f(24u).x > 0.0) {
        let glow = textureSampleLevel(t1, smooth_s, uv, 0.0).rgb * f(24u).x;
        c = c + glow * (1.0 - min(c, vec3<f32>(1.0)) * 0.6);
    }
    c = graded(pow(min(c, vec3<f32>(1.0)), vec3<f32>(f(24u).z)));
    if (f(27u).w > 0.0) {
        let m = (vec2<f32>(p) - f(29u).xy) / max(f(29u).zw - f(29u).xy, vec2<f32>(1.0)) - 0.5;
        c = c * (1.0 - f(27u).w * smoothstep(0.12, 0.62, dot(m, m) * 1.6));
    }
    c = c + (noise(vec2<f32>(p) + f(9u).w * 0.37) - 0.5) / 255.0;  // (or soft light would show its steps)
    textureStore(out8, p, vec4<f32>(clamp(c, vec3<f32>(0.0), vec3<f32>(1.0)), pixel.a));
}

// --- edges, detail and grain, last of all

fn pick(p: vec2<i32>) -> vec3<f32> {
    return textureLoad(t0, clamp(p, vec2<i32>(f(29u).xy), vec2<i32>(f(29u).zw)), 0).rgb;
}

@compute @workgroup_size(8, 8)
fn finish(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out8))) {
        return;
    }
    let p = vec2<i32>(id.xy);
    let pixel = textureLoad(t0, p, 0);
    var c = pixel.rgb;
    if (f(28u).z > 0.0) {
        // FXAA, the short form: blur along an edge, not across it.
        let nw = luma(pick(p + vec2<i32>(-1, -1)));
        let ne = luma(pick(p + vec2<i32>(1, -1)));
        let sw = luma(pick(p + vec2<i32>(-1, 1)));
        let se = luma(pick(p + vec2<i32>(1, 1)));
        let m = luma(c);
        let low = min(m, min(min(nw, ne), min(sw, se)));
        let high = max(m, max(max(nw, ne), max(sw, se)));
        if (high - low > max(0.04, high * 0.12)) {
            var dir = vec2<f32>(-((nw + ne) - (sw + se)), (nw + sw) - (ne + se));
            let least = 1.0 / (min(abs(dir.x), abs(dir.y)) + max((nw + ne + sw + se) * 0.03125, 0.0078125));
            dir = clamp(dir * least, vec2<f32>(-8.0), vec2<f32>(8.0)) * f(8u).zw;
            let uv = (vec2<f32>(p) + 0.5) * f(8u).zw;
            let a = 0.5 * (textureSampleLevel(t0, smooth_s, uv + dir * (1.0 / 3.0 - 0.5), 0.0).rgb + textureSampleLevel(t0, smooth_s, uv + dir * (2.0 / 3.0 - 0.5), 0.0).rgb);
            let b = a * 0.5 + 0.25 * (textureSampleLevel(t0, smooth_s, uv - dir * 0.5, 0.0).rgb + textureSampleLevel(t0, smooth_s, uv + dir * 0.5, 0.0).rgb);
            let lb = luma(b);
            c = select(b, a, lb < low || lb > high);
        }
    }
    if (f(26u).w > 0.0) {
        // Contrast-adaptive sharpening: less where the picture is already hard. Neighbours are a pixel of
        // the console's third away at high resolutions, or it would sharpen what no eye can see.
        let s = max(i32(f(9u).x) / 3, 1);
        let n = pick(p + vec2<i32>(0, -s));
        let e = pick(p + vec2<i32>(s, 0));
        let o = pick(p + vec2<i32>(0, s));
        let w = pick(p + vec2<i32>(-s, 0));
        let low = min(min(min(n, e), min(o, w)), c);
        let high = max(max(max(n, e), max(o, w)), c);
        let k = -sqrt(clamp(min(low, 1.0 - high) / max(high, vec3<f32>(1e-3)), vec3<f32>(0.0), vec3<f32>(1.0))) * f(26u).w;
        c = clamp((c + (n + e + o + w) * k) / (1.0 + 4.0 * k), vec3<f32>(0.0), vec3<f32>(1.0));
    }
    if (f(28u).x > 0.0) {
        let cell = floor(vec2<f32>(p) / max(f(9u).x * 0.5, 1.0));
        let g = fract(sin(dot(cell, vec2<f32>(12.9898, 78.233)) + f(9u).w * 1.7) * 43758.5453) - 0.5;
        c = clamp(c + g * f(28u).x * (1.0 - luma(c) * 0.6), vec3<f32>(0.0), vec3<f32>(1.0));
    }
    textureStore(out8, p, vec4<f32>(c, pixel.a));
}

// --- for UPSCALING and TAA (upscale.inl): where every dot of the picture was a frame ago

struct Move {
    @builtin(position) at: vec4<f32>,
    @location(0) by: vec2<f32>,
}

// The people's triangles again: three words a corner, x | y << 16 in sixteenths of a pixel, z, and x | y << 16 a frame before.
@vertex
fn vs_moves(@builtin(vertex_index) i: u32) -> Move {
    let scale = f(9u).x;
    let now = vec2<f32>(f32(casters[i * 3u] & 0xFFFFu), f32(casters[i * 3u] >> 16u)) / 16.0;
    let before = vec2<f32>(f32(casters[i * 3u + 2u] & 0xFFFFu), f32(casters[i * 3u + 2u] >> 16u)) / 16.0;
    let p = ((now - f(9u).yz) * scale + 0.5 * scale + f(45u).xy) * f(8u).zw * 2.0 - 1.0;
    var o: Move;
    o.at = vec4<f32>(p.x, -p.y, clamp(f32(casters[i * 3u + 1u]) / 65536.0, 0.0, 1.0), 1.0);
    o.by = (before - now) * scale;
    return o;
}

@fragment
fn fs_moves(in: Move) -> @location(0) vec4<f32> {
    return vec4<f32>(in.by, 1.0, 0.0);
}

// Scenery moves as the camera does; a person as their triangles say. Also the scene and its depths once more, for the upscaler.
@compute @workgroup_size(8, 8)
fn vectors(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let p = vec2<i32>(id.xy);
    let w = far_at(p);
    let here = vec2<f32>(p) - f(45u).xy;
    let at = vec4<f32>(world_at(here, w), 1.0);
    let before = at.x * f(4u) + at.y * f(5u) + at.z * f(6u) + f(7u);
    var by = vec2<f32>(0.0);
    if (before.w > 1e-3) {
        by = (before.xy / before.w - f(9u).yz) * f(9u).x - here;
    }
    if (dist_at(p) < 0.0) {
        var m = textureLoad(t1, p, 0);
        for (var i = 0; i < 4 && m.z == 0.0; i = i + 1) {  // a dot on the rim, which the other drawing did not count
            let side = array<vec2<i32>, 4>(vec2<i32>(1, 0), vec2<i32>(-1, 0), vec2<i32>(0, 1), vec2<i32>(0, -1))[i];
            m = textureLoad(t1, clamp(p + side, vec2<i32>(0), vec2<i32>(textureDimensions(t1)) - 1), 0);
        }
        if (m.z > 0.0) {
            by = m.xy;
        }
    }
    textureStore(out16, p, vec4<f32>(by, 0.0, 0.0));
    textureStore(out8, p, vec4<f32>(textureLoad(t0, p, 0).rgb, 1.0));
    textureStore(out32, p, vec4<f32>(clamp(f(46u).x / max(w, 1e-3), 0.0, 1.0), 0.0, 0.0, 0.0));
}

// The picture of the frames before at a place between dots (Catmull and Rom's curve; nine smooth reads for sixteen dots).
fn past_at(uv: vec2<f32>) -> vec3<f32> {
    let size = f(8u).xy;
    let at = uv * size;
    let middle = floor(at - 0.5) + 0.5;
    let t = at - middle;
    let w0 = t * (-0.5 + t * (1.0 - 0.5 * t));
    let w1 = 1.0 + t * t * (-2.5 + 1.5 * t);
    let w2 = t * (0.5 + t * (2.0 - 1.5 * t));
    let w3 = t * t * (-0.5 + 0.5 * t);
    let w12 = w1 + w2;
    let a = (middle - 1.0) / size;
    let b = (middle + w2 / w12) / size;
    let c = (middle + 2.0) / size;
    var sum = textureSampleLevel(t1, smooth_s, b, 0.0).rgb * w12.x * w12.y;
    sum = sum + textureSampleLevel(t1, smooth_s, vec2<f32>(a.x, b.y), 0.0).rgb * w0.x * w12.y;
    sum = sum + textureSampleLevel(t1, smooth_s, vec2<f32>(c.x, b.y), 0.0).rgb * w3.x * w12.y;
    sum = sum + textureSampleLevel(t1, smooth_s, vec2<f32>(b.x, a.y), 0.0).rgb * w12.x * w0.y;
    sum = sum + textureSampleLevel(t1, smooth_s, vec2<f32>(b.x, c.y), 0.0).rgb * w12.x * w3.y;
    let all = w12.x * w12.y + w0.x * w12.y + w3.x * w12.y + w12.x * w0.y + w12.x * w3.y;
    return max(sum / all, vec3<f32>(0.0));
}

// TAA: this picture and the ones before it, each dot taken from where it was. What does not fit the dots around it is forgotten.
@compute @workgroup_size(8, 8)
fn steady(@builtin(global_invocation_id) id: vec3<u32>) {
    if (!inside(id.xy, textureDimensions(out16))) {
        return;
    }
    let p = vec2<i32>(id.xy);
    var sum = vec3<f32>(0.0);
    var squares = vec3<f32>(0.0);
    var low = vec3<f32>(1.0);
    var high = vec3<f32>(0.0);
    var smooth_now = vec3<f32>(0.0);
    var weights = 0.0;
    var nearest = p;
    var near = 1e30;
    for (var y = -1; y <= 1; y = y + 1) {
        for (var x = -1; x <= 1; x = x + 1) {
            let q = p + vec2<i32>(x, y);
            let c = pick(q);
            sum = sum + c;
            squares = squares + c * c;
            low = min(low, c);
            high = max(high, c);
            let off = vec2<f32>(f32(x), f32(y)) - f(45u).xy;  // where that dot's scene belongs
            let k = exp(-2.3 * dot(off, off));
            smooth_now = smooth_now + c * k;
            weights = weights + k;
            let w = far_at(q);
            if (w < near) {
                near = w;
                nearest = q;
            }
        }
    }
    let now = smooth_now / weights;
    let by = textureLoad(t2, clamp(nearest, vec2<i32>(f(29u).xy), vec2<i32>(f(29u).zw)), 0).xy;
    let was = (vec2<f32>(p) + 0.5 + by) * f(8u).zw;
    if (f(45u).z > 0.0 || any(was < vec2<f32>(0.0)) || any(was > vec2<f32>(1.0))) {
        textureStore(out16, p, vec4<f32>(now, 1.0));
        return;
    }
    let mean = sum / 9.0;
    let wide = sqrt(max(squares / 9.0 - mean * mean, vec3<f32>(0.0))) * 1.25;
    let past = clamp(past_at(was), max(low, mean - wide), min(high, mean + wide));
    let k = clamp(0.07 + length(by) * 0.004, 0.07, 0.2);
    textureStore(out16, p, vec4<f32>(mix(past, now, k), 1.0));
}

// --- for hidden.cpp: how near the scenery is, for two by two of the console's dots the farthest of them

fn z_word(x: u32, y: u32) -> f32 {
    let scale = u32(f(9u).x);
    let format = u32(f(35u).w);
    var table = 2048u;
    var tall = 32u;
    if (format == 0x32u || format == 0x3Au) {
        table = select(12288u, 16384u, format == 0x3Au);
        tall = 64u;
    }
    let at = u32(f(35u).z) * 256u + (x / 64u + (y / tall) * u32(f(35u).y)) * 8192u + tables[table + (y % tall) * 64u + (x & 63u)];
    var z = vram[((at & 0x3FFFFFu) >> 2u) * scale * scale];
    if (tall == 64u) {
        z = (z >> ((at & 2u) * 8u)) & 0xFFFFu;
    } else if (format == 0x31u) {
        z = z & 0xFFFFFFu;
    }
    return f32(z);
}

@compute @workgroup_size(8, 8)
fn walls(@builtin(global_invocation_id) id: vec3<u32>) {
    let p = id.xy * 2u;
    let z = min(min(z_word(p.x, p.y), z_word(p.x + 1u, p.y)), min(z_word(p.x, p.y + 1u), z_word(p.x + 1u, p.y + 1u)));
    textureStore(out32, id.xy, vec4<f32>(z, 0.0, 0.0, 0.0));
}
