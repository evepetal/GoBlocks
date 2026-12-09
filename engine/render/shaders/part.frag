#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
// Part surfaces: a procedural material pattern (numbers match Pattern in
// materials.hpp), then sun, sky and highlight lighting.

layout(location = 0) in vec3 world_pos;
layout(location = 1) in vec3 world_normal;
layout(location = 2) in vec3 local_pos;
layout(location = 3) in vec3 local_normal;
layout(location = 4) in vec4 color;
layout(location = 5) flat in vec4 material;
layout(location = 6) flat in vec4 extra;
layout(location = 7) flat in vec4 size;
layout(location = 8) flat in vec4 maps;     // surface map layers: colour, normal, roughness, metalness; -1 none
layout(location = 9) flat in vec4 surface;  // x: studs per copy of the maps (0: mesh UVs), y: Enum.AlphaMode, z: pixelated
layout(location = 10) in vec2 mesh_uv;      // the mesh's texture coordinates (SurfaceAppearance)
layout(location = 11) flat in vec4 tint;    // SurfaceAppearance.Color, sRGB

layout(location = 0) out vec4 out_color;

layout(set = 3, binding = 0) uniform Light {
    vec4 sun_direction;    // xyz toward the light (the sun, or the moon at night), w = Lighting.Brightness
    vec4 light_color;      // that light's colour and strength, linear; w = 1 while drawing see-through parts
    vec4 ambient;          // Lighting.Ambient
    vec4 outdoor_ambient;  // Lighting.OutdoorAmbient
    vec4 shift_top;        // Lighting.ColorShift_Top
    vec4 shift_bottom;     // Lighting.ColorShift_Bottom, w = Lighting.ShadowSoftness
    vec4 camera_position;  // xyz, w = seconds since start (for ForceField)
    mat4 shadow_matrix;    // world to the sun's shadow map (shadows.hpp)
    vec4 shadow_params;    // on (1/0), studs per map texel, 1 / map depth range in studs, shadow distance
    SkyParams sky;
};

// The sun's shadow map, compared in hardware: a lookup returns how much of
// the filtered area is lit (1) rather than a depth.
layout(set = 2, binding = 0) uniform sampler2DShadow shadow_map;
// MaterialVariant maps (design note 0035): one layer per image, shared by
// every part (textures.hpp).
layout(set = 2, binding = 1) uniform sampler2DArray surface_maps;
layout(set = 2, binding = 2) uniform sampler2DArray surface_maps_nearest;  // ResampleMode Pixelated

vec4 surface_map(vec2 uv, float layer) {
    return surface.z > 0.5 ? texture(surface_maps_nearest, vec3(uv, layer)) : texture(surface_maps, vec3(uv, layer));
}

// How much sunlight reaches p: 1 in the open, 0 in full shadow. n faces the
// viewer.
float sun_visibility(vec3 p, vec3 n) {
    if (shadow_params.x < 0.5) return 1.0;
    float texel = shadow_params.y;
    // Look up a point pushed a little off the surface, so a surface does
    // not shadow itself through the map's limited resolution ("acne").
    vec4 c = shadow_matrix * vec4(p + n * texel * 1.5, 1.0);
    vec2 uv = vec2(c.x * 0.5 + 0.5, 0.5 - c.y * 0.5);
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))) || c.z > 1.0) return 1.0;
    float depth = c.z - texel * shadow_params.z;  // and a texel of bias in depth
    // 3x3 taps, each already filtered over 2x2 texels: soft enough to hide
    // the texel steps, cheap enough for every pixel.
    // ShadowSoftness spreads the taps: the default 0.2 keeps them a texel apart.
    vec2 step = (0.5 + 2.5 * shift_bottom.w) / vec2(textureSize(shadow_map, 0));
    float lit = 0.0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) lit += texture(shadow_map, vec3(uv + vec2(x, y) * step, depth));
    lit /= 9.0;
    // Fade out over the last fifth of the shadowed distance, so the edge of
    // the map is not a visible line.
    float dist = length(camera_position.xyz - p);
    float fade = clamp((dist - shadow_params.w * 0.8) / (shadow_params.w * 0.2), 0.0, 1.0);
    return mix(lit, 1.0, fade);
}

// Box mapping: flatten the stud-space position onto the face the normal
// points at most, the way Studio lays textures on parts.
vec2 face_uv(vec3 p, vec3 n) {
    vec3 a = abs(n);
    if (a.x >= a.y && a.x >= a.z) return p.zy;
    if (a.y >= a.z) return p.xz;
    return p.xy;
}

// Bends normal n by tangent-space normal t (from a normal map) laid on the
// surface by uv. The tangent frame comes from how p and uv change across
// the pixel, so meshes need no stored tangents.
vec3 perturb_normal(vec3 n, vec3 p, vec2 uv, vec3 t) {
    vec3 dp1 = dFdx(p), dp2 = dFdy(p);
    vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
    vec3 tangent = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 bitangent = dp2perp * duv1.y + dp1perp * duv2.y;
    float len = max(dot(tangent, tangent), dot(bitangent, bitangent));
    if (len < 1e-20) return n;  // uv does not change here: nothing to bend by
    float s = inversesqrt(len);
    return normalize(mat3(tangent * s, bitangent * s, n) * t);
}

// Returns a brightness multiplier around 1, plus an emissive amount in .y.
vec2 pattern(int kind, vec2 uv, vec3 p, float contrast) {
    float c = contrast;
    if (kind == 0) {  // Plain: very fine grain
        return vec2(1.0 + c * (value_noise(uv * 8.0) - 0.5), 0.0);
    }
    if (kind == 3) {  // WoodGrain: rings around the part's long axis
        vec3 q = p;
        float r = (size.x >= size.y && size.x >= size.z) ? length(q.yz)
                : (size.y >= size.z ? length(q.xz) : length(q.xy));
        r += value_noise3(p * 0.6) * 0.8;
        float ring = fract(r * 2.2);
        return vec2(1.0 + c * (smoothstep(0.0, 0.5, ring) * smoothstep(1.0, 0.5, ring) - 0.5) * 1.6
                    + c * 0.3 * (value_noise(uv * vec2(1.0, 14.0)) - 0.5), 0.0);
    }
    if (kind == 4) {  // Planks: boards a stud wide, ends staggered per row
        float row = floor(uv.y);
        float along = uv.x + hash12(vec2(row, 3.0)) * 4.0;
        float seam = min(fract(uv.y), 1.0 - fract(uv.y));
        float end = min(fract(along / 4.0), 1.0 - fract(along / 4.0)) * 4.0;
        float edge = smoothstep(0.0, 0.05, min(seam, end));
        float tone = hash12(vec2(row, floor(along / 4.0))) - 0.5;
        float grain = value_noise(vec2(along * 1.5, uv.y * 20.0)) - 0.5;
        return vec2((1.0 + c * (tone + grain * 0.6)) * mix(0.55, 1.0, edge), 0.0);
    }
    if (kind == 5) {  // Veins
        float v = abs(sin((uv.x + uv.y) * 1.3 + fbm(uv * 1.5) * 6.0));
        return vec2(1.0 - c * pow(1.0 - v, 6.0) * 1.5 + c * 0.2 * (fbm(uv * 3.0) - 0.5), 0.0);
    }
    if (kind == 6) {  // Speckle
        float n = fbm(uv * 2.0) - 0.5 + (value_noise(uv * 11.0) - 0.5) * 0.6;
        return vec2(1.0 + c * n * 1.4, 0.0);
    }
    if (kind == 7) {  // Bricks: courses half a tile tall, every other one shifted
        vec2 b = uv * vec2(1.0, 2.0);
        b.x += mod(floor(b.y), 2.0) * 0.5;
        vec2 f = fract(b);
        float mortar = smoothstep(0.0, 0.05, min(min(f.x, 1.0 - f.x) * 0.5, min(f.y, 1.0 - f.y)));
        float tone = hash12(floor(b)) - 0.5;
        return vec2(mix(1.0 - c * 1.2, 1.0 + c * tone + c * 0.3 * (value_noise(uv * 10.0) - 0.5), mortar), 0.0);
    }
    if (kind == 8) {  // Cells: rounded stones with dark gaps
        vec2 d = cells(uv);
        float gap = smoothstep(0.02, 0.12, d.y - d.x);
        float tone = value_noise(uv * 3.0) - 0.5;
        return vec2(mix(1.0 - c * 1.5, 1.0 + c * (0.3 - d.x * 0.5 + tone * 0.4), gap), 0.0);
    }
    if (kind == 9) {  // Treads: raised diagonal bars in a criss-cross
        vec2 g = fract(uv * 2.0) - 0.5;
        bool flip = mod(floor(uv.x * 2.0) + floor(uv.y * 2.0), 2.0) > 0.5;
        float t = flip ? (g.x + g.y) : (g.x - g.y);
        float o = flip ? (g.x - g.y) : (g.x + g.y);
        float bar = smoothstep(0.12, 0.08, abs(t)) * smoothstep(0.42, 0.36, abs(o));
        return vec2(1.0 + c * (bar * 1.2 - 0.2), 0.0);
    }
    if (kind == 10 || kind == 15) {  // Brushed metal, and Rust on top of it
        float n = value_noise(vec2(uv.x * 0.6, uv.y * 60.0)) - 0.5;
        float m = 1.0 + c * n;
        if (kind == 15) {
            float blot = smoothstep(0.45, 0.65, fbm(uv * 0.8));
            m *= mix(1.0, 0.55 + 0.3 * value_noise(uv * 6.0), blot);
        }
        return vec2(m, 0.0);
    }
    if (kind == 11) {  // Blades: dense two-tone speckle
        float n = value_noise(uv * 9.0) * 0.6 + value_noise(uv * 23.0) * 0.4;
        return vec2(1.0 + c * (n - 0.5) * 1.8 + c * 0.4 * (fbm(uv * 0.4) - 0.5), 0.0);
    }
    if (kind == 12) {  // Weave: alternating over-under threads
        vec2 g = fract(uv * 4.0);
        bool over = mod(floor(uv.x * 4.0) + floor(uv.y * 4.0), 2.0) > 0.5;
        float thread = over ? sin(g.x * 3.14159) : sin(g.y * 3.14159);
        return vec2(1.0 + c * (thread - 0.7), 0.0);
    }
    if (kind == 13) {  // Shield: moving bands, mostly glow
        float t = camera_position.w;
        float band = 0.5 + 0.5 * sin((uv.x + uv.y) * 3.0 + t * 2.0 + fbm(uv + t * 0.2) * 4.0);
        return vec2(1.0, 0.4 + 0.6 * band);
    }
    if (kind == 14) {  // LavaCracks: dark plates, glowing seams
        vec2 d = cells(uv);
        float seam = 1.0 - smoothstep(0.0, 0.08, d.y - d.x);
        return vec2(mix(1.0 - c, 1.0, seam), seam);
    }
    if (kind == 16) {  // Tiles: square tiles, thin grout, slight tone change per tile
        vec2 f = fract(uv);
        float grout = smoothstep(0.0, 0.04, min(min(f.x, 1.0 - f.x), min(f.y, 1.0 - f.y)));
        float tone = hash12(floor(uv)) - 0.5;
        return vec2(mix(1.0 - c * 1.5, 1.0 + c * 0.3 * tone, grout), 0.0);
    }
    return vec2(1.0, 0.0);  // 1 Smooth, 2 Glow
}

// The spawn pad's top-face mark: a ring around a four-pointed star. An
// original design; any GoBlocks-made decal would go here too.
float spawn_mark(vec3 p, vec3 n) {
    if (n.y < 0.5) return 0.0;
    vec2 q = p.xz / (min(size.x, size.z) * 0.5);  // -1..1 across the shorter side
    float r = length(q);
    float ring = smoothstep(0.04, 0.0, abs(r - 0.72) - 0.06);
    // Four-pointed star: the nearer of two stretched diamonds.
    vec2 a = abs(q);
    float d = min(a.x * 0.25 + a.y, a.y * 0.25 + a.x);
    float star = smoothstep(0.03, 0.0, d - 0.42);
    return max(ring, star);
}

void main() {
    int kind = int(material.x + 0.5);
    float scale = max(material.y, 0.01);
    float contrast = material.z;
    float roughness = material.w;
    float specular = extra.x;
    float emissive = extra.y;
    float reflectance = extra.z;

    vec2 uv = face_uv(local_pos, local_normal) / scale;
    vec2 pat = pattern(kind, uv, local_pos / scale, contrast);

    vec3 base = to_linear(color.rgb) * max(pat.x, 0.0);
    // Image maps (design note 0035). A MaterialVariant's tile in studs on
    // the face the normal points at most; image rows run top down, so v is
    // flipped to keep the image upright on side faces. A SurfaceAppearance's
    // follow the mesh's UVs.
    bool tiled = surface.x > 0.0;
    vec2 tile_uv = tiled ? face_uv(local_pos, local_normal) * vec2(1.0, -1.0) / surface.x : mesh_uv;
    float alpha_scale = 1.0;
    if (maps.x >= 0.0) {
        vec4 m = surface_map(tile_uv, maps.x);
        vec3 c = to_linear(m.rgb);
        vec3 t = to_linear(tint.rgb);
        int alpha_mode = int(surface.y + 0.5);
        if (tiled) {
            base = to_linear(color.rgb) * c;  // a variant's map is tinted by the part's Color
        } else if (alpha_mode == 0) {
            base = mix(to_linear(color.rgb), c * t, m.a);  // Overlay: the part's Color shows where it is clear
        } else if (alpha_mode == 2) {
            base = c * mix(vec3(1.0), t, m.a);  // TintMask: Color tints where the alpha is solid
        } else {
            base = c * t;  // Transparency and Opaque
            if (alpha_mode == 1) {
                // Solid parts cut the clear areas out; see-through ones
                // (Transparency 0.02 and up) fade by the alpha.
                if (light_color.w < 0.5 && m.a < 0.5) discard;
                alpha_scale = m.a;
            }
        }
        pat = vec2(1.0, 0.0);
    }
    if (maps.z >= 0.0) roughness = surface_map(tile_uv, maps.z).r;
    float metal = maps.w >= 0.0 ? surface_map(tile_uv, maps.w).r : 0.0;
    if (size.w > 0.5) base = mix(base, base * 0.35, spawn_mark(local_pos, local_normal));
    emissive = max(emissive, pat.y);

    vec3 n = normalize(world_normal);
    if (!gl_FrontFacing) n = -n;
    if (maps.y >= 0.0) {
        vec3 t = surface_map(tile_uv, maps.y).xyz * 2.0 - 1.0;
        t.y = -t.y;  // OpenGL-style maps: green points up the image, and v runs down it
        n = perturb_normal(n, world_pos, tile_uv, t);
    }
    vec3 l = normalize(sun_direction.xyz);
    vec3 v = normalize(camera_position.xyz - world_pos);
    float brightness = sun_direction.w;

    // Sun (or moon): wrapped diffuse so faces turned away are not pitch
    // black, and only a quarter where another part blocks it (shadows stay
    // soft, as the sky lights them).
    float visible = sun_visibility(world_pos, n);
    float facing = dot(n, l);
    float diffuse = clamp(facing * 0.8 + 0.2, 0.0, 1.0) * mix(0.25, 1.0, visible);
    vec3 sun = light_color.rgb * diffuse * (0.35 * brightness / 3.0 + 0.45);
    // ColorShift_Top tints faces lit by the sun, ColorShift_Bottom the faces
    // turned away from it.
    sun += to_linear(shift_top.rgb) * light_color.rgb * max(facing, 0.0) * visible;
    sun += to_linear(shift_bottom.rgb) * light_color.rgb * max(-facing, 0.0);
    // Sky light from above, Ambient from below, mixed by how much the face
    // looks up. The open sky gives less at night.
    float day = sky.misc.x;
    vec3 amb = mix(to_linear(ambient.rgb) + 0.12, to_linear(outdoor_ambient.rgb) + 0.32 * mix(0.15, 1.0, day),
                   n.y * 0.5 + 0.5);
    // Metals take little diffuse light; their highlight and reflection take
    // the surface colour instead (tuned by eye).
    vec3 lit = base * (sun + amb) * mix(1.0, 0.25, metal);

    vec3 h = normalize(l + v);
    float shininess = exp2(10.0 * (1.0 - roughness) + 1.0);
    vec3 highlight = mix(vec3(specular), base, metal);
    lit += light_color.rgb * highlight * (pow(max(dot(n, h), 0.0), shininess) * diffuse * visible);

    // Reflectance mirrors the sky, more at glancing angles.
    float fresnel = pow(1.0 - max(dot(n, v), 0.0), 5.0);
    lit = mix(lit, sky_dome(reflect(-v, n), sky), clamp(reflectance + reflectance * fresnel, 0.0, 1.0));
    lit += sky_dome(reflect(-v, n), sky) * base * (metal * 0.5 * (1.0 - roughness));

    // Neon and other glowing looks ignore lighting and bloom a little past white.
    lit = mix(lit, to_linear(color.rgb) * 1.4 * max(pat.x, 0.5), emissive);

    // Fog or Atmosphere between the camera and this point, then exposure.
    float dist = length(world_pos - camera_position.xyz);
    lit = apply_air(lit, -v, dist, sky) * sky.misc.z;

    float alpha = color.a * alpha_scale;
    if (kind == 13) alpha *= 0.35 + 0.5 * pat.y;
    // Linear colour for the post effects. Solid parts put their distance in
    // alpha (depth of field and sun rays read it); see-through parts are
    // blended by their alpha and leave the distance behind them alone.
    out_color = vec4(lit, light_color.w > 0.5 ? alpha : min(dist, kSkyDistance));
}
