#version 450
// The interface's colour, cut to each quad's clip rectangle (the
// ClipsDescendants and ScrollingFrame windows of engine/gui). Letters take
// their shape from the glyph atlas's coverage; images multiply the colour
// by their own. Colours are
// written as given: GUI colours are sRGB values, like the rest of the
// colour target.

layout(location = 0) in vec2 gui_pos;
layout(location = 1) flat in vec4 color;
layout(location = 2) flat in vec4 clip;
layout(location = 3) in vec2 uv;
layout(location = 4) flat in vec4 kind;  // x: 0 filled, 1 letter, 2 image; y: corner radius; z: ring width;
                                         // w: 1 + its gradient's slot, 0 for none
layout(location = 5) flat in vec4 rect;  // the quad: x, y, width, height

// SDL_gpu puts a fragment shader's samplers in set 2. The renderer binds
// the glyph atlas (one channel: coverage) for fills and letters, and the
// image for images.
layout(set = 2, binding = 0) uniform sampler2D tex;

layout(location = 0) out vec4 out_color;

// x = 1 when drawing into the scene image (world interfaces), whose colour
// is linear; the screen interface goes onto the finished sRGB picture.
layout(set = 3, binding = 0) uniform GuiOutput {
    vec4 output_params;
};

// The UIGradients (GuiGradientSlots in renderer.cpp), in the same buffer
// as the quads, after them. A quad's kind.w - 1 is its gradient's slot, a
// slot being one quad's room (5 vec4s). A gradient is 33 vec4s: the
// object's box (x, y, w, h); cos and sin of the rotation, and the offset;
// the colour and transparency key counts; 20 colour keys (time, r, g, b);
// 20 transparency keys, two per vec4 (time, value, time, value).
layout(std430, set = 2, binding = 1) readonly buffer GuiSlots {
    vec4 slots[];
};

// Colour (rgb) and opacity (a) of gradient i at GUI pixel p. The position
// along the gradient is worked out in the box's own 0..1 space, so a
// rotated gradient stretches with the box (a guess; the docs do not say).
vec4 gradient_at(int slot, vec2 p) {
    int b = slot * 5;
    vec4 box = slots[b];
    vec4 turn = slots[b + 1];
    vec2 u = (p - box.xy) / max(box.zw, vec2(1e-6)) - 0.5 - turn.zw;
    float t = clamp(dot(u, turn.xy) + 0.5, 0.0, 1.0);

    int colors = int(slots[b + 2].x);
    vec3 c = slots[b + 3].yzw;
    for (int k = 1; k < colors; ++k) {
        vec4 lo = slots[b + 2 + k], hi = slots[b + 3 + k];
        c = hi.yzw;
        if (t <= hi.x) {
            c = mix(lo.yzw, hi.yzw, hi.x > lo.x ? clamp((t - lo.x) / (hi.x - lo.x), 0.0, 1.0) : 1.0);
            break;
        }
    }

    int numbers = int(slots[b + 2].y);
    vec4 first = slots[b + 23];
    float transparency = first.y;
    for (int k = 1; k < numbers; ++k) {
        vec4 lo4 = slots[b + 23 + (k - 1) / 2], hi4 = slots[b + 23 + k / 2];
        vec2 lo = (k - 1) % 2 == 0 ? lo4.xy : lo4.zw;
        vec2 hi = k % 2 == 0 ? hi4.xy : hi4.zw;
        transparency = hi.y;
        if (t <= hi.x) {
            transparency = mix(lo.y, hi.y, hi.x > lo.x ? clamp((t - lo.x) / (hi.x - lo.x), 0.0, 1.0) : 1.0);
            break;
        }
    }
    return vec4(c, 1.0 - clamp(transparency, 0.0, 1.0));
}

// Signed distance from p to the edge of a rounded rectangle (negative
// inside), for UICorner corners and UIStroke bands.
float rounded_box(vec2 p, vec2 half_size, float radius) {
    vec2 q = abs(p) - half_size + radius;
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius;
}

void main() {
    if (gui_pos.x < clip.x || gui_pos.y < clip.y || gui_pos.x > clip.z || gui_pos.y > clip.w) discard;
    if (kind.x > 1.5) {
        out_color = color * texture(tex, uv);
    } else {
        float coverage = kind.x > 0.5 ? texture(tex, uv).r : 1.0;
        out_color = vec4(color.rgb, color.a * coverage);
    }
    if (kind.y > 0.0 || kind.z > 0.0) {
        // One pixel of soft edge, so curves are not jagged.
        vec2 half_size = rect.zw * 0.5;
        float d = rounded_box(gui_pos - rect.xy - half_size, half_size, min(kind.y, min(half_size.x, half_size.y)));
        float shape = clamp(0.5 - d, 0.0, 1.0);
        if (kind.z > 0.0) shape *= clamp(0.5 + d + kind.z, 0.0, 1.0);  // only the band inside the edge
        out_color.a *= shape;
    }
    if (kind.w > 0.5) out_color *= gradient_at(int(kind.w + 0.5) - 1, gui_pos);
    if (output_params.x > 0.5) out_color.rgb = pow(out_color.rgb, vec3(2.2));
}
