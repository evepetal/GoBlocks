#version 450
// The interface's colour, cut to each quad's clip rectangle (the
// ClipsDescendants and ScrollingFrame windows of engine/gui). Letters take
// their shape from the glyph atlas's coverage. Colours are
// written as given: GUI colours are sRGB values, like the rest of the
// colour target.

layout(location = 0) in vec2 gui_pos;
layout(location = 1) flat in vec4 color;
layout(location = 2) flat in vec4 clip;
layout(location = 3) in vec2 uv;
layout(location = 4) flat in float textured;

// SDL_gpu puts a fragment shader's samplers in set 2.
layout(set = 2, binding = 0) uniform sampler2D atlas;  // one channel: coverage

layout(location = 0) out vec4 out_color;

void main() {
    if (gui_pos.x < clip.x || gui_pos.y < clip.y || gui_pos.x > clip.z || gui_pos.y > clip.w) discard;
    float coverage = textured > 0.5 ? texture(atlas, uv).r : 1.0;
    out_color = vec4(color.rgb, color.a * coverage);
}
