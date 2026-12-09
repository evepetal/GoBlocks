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
layout(location = 4) flat in float kind;  // 0 filled, 1 letter, 2 image

// SDL_gpu puts a fragment shader's samplers in set 2. The renderer binds
// the glyph atlas (one channel: coverage) for fills and letters, and the
// image for images.
layout(set = 2, binding = 0) uniform sampler2D tex;

layout(location = 0) out vec4 out_color;

void main() {
    if (gui_pos.x < clip.x || gui_pos.y < clip.y || gui_pos.x > clip.z || gui_pos.y > clip.w) discard;
    if (kind > 1.5) {
        out_color = color * texture(tex, uv);
    } else {
        float coverage = kind > 0.5 ? texture(tex, uv).r : 1.0;
        out_color = vec4(color.rgb, color.a * coverage);
    }
}
