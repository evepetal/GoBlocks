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
layout(location = 4) flat in vec4 kind;  // x: 0 filled, 1 letter, 2 image; y: corner radius; z: ring width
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
    if (output_params.x > 0.5) out_color.rgb = pow(out_color.rgb, vec3(2.2));
}
