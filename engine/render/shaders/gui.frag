#version 450
// The interface's colour, cut to each quad's clip rectangle (the
// ClipsDescendants and ScrollingFrame windows of engine/gui). Colours are
// written as given: GUI colours are sRGB values, like the rest of the
// colour target.

layout(location = 0) in vec2 gui_pos;
layout(location = 1) flat in vec4 color;
layout(location = 2) flat in vec4 clip;

layout(location = 0) out vec4 out_color;

void main() {
    if (gui_pos.x < clip.x || gui_pos.y < clip.y || gui_pos.x > clip.z || gui_pos.y > clip.w) discard;
    out_color = color;
}
