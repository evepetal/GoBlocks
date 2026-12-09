// Shared helpers for the GoBlocks part and grid shaders: noise, colour
// space conversion and the sky colour. Included with #include, so every
// shader that needs them compiles its own copy.

vec3 to_linear(vec3 c) { return pow(c, vec3(2.2)); }
vec3 to_srgb(vec3 c) { return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2)); }

// GoBlocks' own integer hash. Every caller passes whole-number cell
// coordinates, which are turned into integers and scrambled with xor-shift
// and multiply rounds. Integer maths gives the same bits on every GPU, so
// patterns look identical everywhere. The multipliers are random odd numbers
// drawn for GoBlocks and checked for avalanche (each input bit flips about
// half the output bits) and for an even spread over a grid of cells.
uint gb_mix(uint h) {
    h ^= h >> 16;
    h *= 0x49a901a7u;
    h ^= h >> 13;
    h *= 0xc4a8b3f7u;
    h ^= h >> 16;
    return h;
}
float gb_unit(uint h) { return float(h >> 8) * (1.0 / 16777216.0); }  // 0..1 from the top 24 bits

float hash12(vec2 p) {
    uvec2 q = uvec2(ivec2(floor(p)));
    return gb_unit(gb_mix(q.x ^ gb_mix(q.y * 0xc4ba507bu)));
}
vec2 hash22(vec2 p) {
    uvec2 q = uvec2(ivec2(floor(p)));
    uint h = gb_mix(q.x ^ gb_mix(q.y * 0xc4ba507bu));
    return vec2(gb_unit(h), gb_unit(gb_mix(h + 0xb438c013u)));
}
float hash13(vec3 p) {
    uvec3 q = uvec3(ivec3(floor(p)));
    return gb_unit(gb_mix(q.x ^ gb_mix(q.y ^ gb_mix(q.z * 0xb438c013u))));
}

float value_noise(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash12(i), hash12(i + vec2(1, 0)), u.x),
               mix(hash12(i + vec2(0, 1)), hash12(i + vec2(1, 1)), u.x), u.y);
}
float value_noise3(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);
    float a = mix(mix(hash13(i), hash13(i + vec3(1, 0, 0)), u.x),
                  mix(hash13(i + vec3(0, 1, 0)), hash13(i + vec3(1, 1, 0)), u.x), u.y);
    float b = mix(mix(hash13(i + vec3(0, 0, 1)), hash13(i + vec3(1, 0, 1)), u.x),
                  mix(hash13(i + vec3(0, 1, 1)), hash13(i + vec3(1, 1, 1)), u.x), u.y);
    return mix(a, b, u.z);
}
float fbm(vec2 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 4; ++i) {
        s += a * value_noise(p);
        p = p * 2.03 + 17.1;
        a *= 0.5;
    }
    return s;
}

// Distance to the nearest and second-nearest random cell centre: the basis
// of the stone and lava patterns.
vec2 cells(vec2 p) {
    vec2 i = floor(p), f = fract(p);
    float d1 = 8.0, d2 = 8.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            vec2 o = vec2(x, y);
            vec2 c = o + 0.15 + 0.7 * hash22(i + o) - f;
            float d = dot(c, c);
            if (d < d1) { d2 = d1; d1 = d; } else if (d < d2) { d2 = d; }
        }
    return sqrt(vec2(d1, d2));
}

// The editor sky: pale at the horizon, deeper blue overhead, a soft grey
// below the horizon, and a gentle glow around the sun. Linear colour.
vec3 sky_color(vec3 dir, vec3 sun) {
    float up = dir.y;
    vec3 zenith = to_linear(vec3(0.36, 0.60, 0.88));
    vec3 horizon = to_linear(vec3(0.78, 0.88, 0.96));
    vec3 ground = to_linear(vec3(0.55, 0.58, 0.62));
    vec3 c = up > 0.0 ? mix(horizon, zenith, pow(up, 0.6)) : mix(horizon, ground, pow(-up, 0.4));
    float s = max(dot(dir, sun), 0.0);
    c += to_linear(vec3(1.0, 0.95, 0.82)) * (pow(s, 600.0) * 4.0 + pow(s, 12.0) * 0.18);
    return c;
}
