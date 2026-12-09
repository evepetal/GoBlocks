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

// Everything the sky and the air depend on, filled from SceneLighting by
// renderer.cpp (sky_params). Colours marked sRGB are as stored on the
// instances; the shaders turn them linear.
struct SkyParams {
    vec4 sun;        // xyz toward the sun, w = Sky.SunAngularSize in radians
    vec4 moon;       // xyz toward the moon, w = Sky.MoonAngularSize in radians
    vec4 misc;       // x = day (1) to night (0), y = StarCount / (4 pi 120^2), the stars' density per sky.frag cell, z = exposure, w = sun and moon shown
    vec4 air;        // Atmosphere: x Density, y Offset, z Haze, w Glare
    vec4 air_color;  // rgb Atmosphere.Color (sRGB), w = 1 when there is an Atmosphere
    vec4 air_decay;  // rgb Atmosphere.Decay (sRGB), w = Atmosphere.StartDistance
    vec4 fog_color;  // rgb Lighting.FogColor (sRGB), w = 1 when Lighting's fog is on
    vec4 fog_range;  // x = FogStart, y = FogEnd
};

// The distance the sky writes into the colour image's alpha (the scene
// image keeps each pixel's distance there for depth of field and sun rays).
// Under half-float's largest value.
const float kSkyDistance = 60000.0;

// How far away the sky counts as being, for Lighting's fog: a FogEnd
// below this greys the sky too, as a small FogEnd does in Studio.
const float kSkyFogDistance = 5000.0;

// The sky's colour in a direction, without the sun, moon and stars (sky.frag
// adds those): a blue day gradient, a deep blue night, a warm band on the
// sun's side at dawn and dusk, and the Atmosphere's haze on top. GoBlocks'
// own model, tuned by eye. Linear colour, before exposure.
vec3 sky_dome(vec3 dir, SkyParams s) {
    float day = s.misc.x;
    vec3 sun = s.sun.xyz;
    float up = dir.y;
    vec3 zenith = mix(to_linear(vec3(0.03, 0.05, 0.12)), to_linear(vec3(0.36, 0.60, 0.88)), day);
    vec3 horizon = mix(to_linear(vec3(0.08, 0.11, 0.20)), to_linear(vec3(0.78, 0.88, 0.96)), day);
    vec3 ground = mix(to_linear(vec3(0.05, 0.06, 0.08)), to_linear(vec3(0.55, 0.58, 0.62)), day);
    vec3 c = up > 0.0 ? mix(horizon, zenith, pow(up, 0.6)) : mix(horizon, ground, pow(-up, 0.4));

    // Dawn and dusk: while the sun is near the horizon, the horizon on its
    // side turns orange.
    float low = 1.0 - smoothstep(0.0, 0.3, abs(sun.y + 0.03));
    float side = 0.5 + 0.5 * dot(normalize(dir.xz + vec2(1e-5)), normalize(sun.xz + vec2(1e-5)));
    c = mix(c, to_linear(vec3(1.0, 0.55, 0.30)), low * side * side * side * exp(-abs(up) * 5.0) * 0.85);

    // A soft glow around the sun by day.
    float toward = max(dot(dir, sun), 0.0);
    c += to_linear(vec3(1.0, 0.95, 0.82)) * pow(toward, 12.0) * 0.18 * day;

    if (s.air_color.w > 0.5) {
        // Haze tints the sky toward Atmosphere.Color near the horizon, and
        // toward Decay away from the sun once there is Glare. Glare also
        // widens the glow around the sun. Density thickens the horizon.
        float haze = s.air.z / (s.air.z + 1.5);
        float near_horizon = pow(1.0 - clamp(up, 0.0, 1.0), 3.0);
        float away = 0.5 - 0.5 * dot(dir, sun);
        vec3 tint = to_linear(mix(s.air_color.rgb, s.air_decay.rgb, away * min(s.air.w, 1.0))) * mix(0.08, 1.0, day);
        c = mix(c, tint, haze * near_horizon);
        c += to_linear(s.air_color.rgb) * s.air.w * haze * pow(toward, 6.0) * 0.4 * day;
        c = mix(c, horizon * 1.05, s.air.x * 0.6 * near_horizon);
    }
    if (s.fog_color.w > 0.5) {
        float f = clamp((kSkyFogDistance - s.fog_range.x) / max(s.fog_range.y - s.fog_range.x, 1e-3), 0.0, 1.0);
        c = mix(c, to_linear(s.fog_color.rgb), f);
    }
    return c;
}

// The air between the camera and a surface `dist` studs away along
// `view_dir` (from the camera): Lighting's linear fog, or with an
// Atmosphere, a fade into the sky's own colour at that point of the
// horizon. Offset darkens what far parts fade to, so their outlines stay.
vec3 apply_air(vec3 lit, vec3 view_dir, float dist, SkyParams s) {
    if (s.fog_color.w > 0.5) {
        float f = clamp((dist - s.fog_range.x) / max(s.fog_range.y - s.fog_range.x, 1e-3), 0.0, 1.0);
        return mix(lit, to_linear(s.fog_color.rgb), f);
    }
    if (s.air_color.w > 0.5) {
        // 0.0015 is a guess: at the default Density (0.395) a part 1,000
        // studs away is about half faded.
        float d = max(dist - s.air_decay.w, 0.0);
        float f = 1.0 - exp(-d * s.air.x * 0.0015);
        vec3 far = sky_dome(normalize(vec3(view_dir.x, max(view_dir.y, 0.0) * 0.3 + 1e-4, view_dir.z)), s);
        return mix(lit, far * (1.0 - 0.7 * s.air.y), f);
    }
    return lit;
}
