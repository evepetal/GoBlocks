#version 450
// Draws the on-screen interface (engine/gui): one instance per GuiQuad,
// a rectangle in GUI pixels with its colour and clip rectangle: filled, a
// letter taken from the glyph atlas, or part of an image.
// The six corners come from the vertex index, so there is no mesh.

layout(location = 0) in vec4 in_rect;   // x, y, width, height in GUI pixels (y down)
layout(location = 1) in vec4 in_color;  // sRGB colour, a = opacity
layout(location = 2) in vec4 in_clip;   // x0, y0, x1, y1 in GUI pixels
layout(location = 3) in vec4 in_uv;     // texture u0, v0, u1, v1
layout(location = 4) in vec4 in_kind;   // x: 0 filled, 1 letter, 2 image; y: corner radius; z: ring width

// GUI pixels to clip space: a flat map for the screen interface, or (for
// BillboardGuis and SurfaceGuis, design note 0032) a canvas placed in the
// 3D view.
layout(set = 1, binding = 0) uniform Canvas {
    mat4 to_clip;
};

layout(location = 0) out vec2 gui_pos;
layout(location = 1) flat out vec4 color;
layout(location = 2) flat out vec4 clip;
layout(location = 3) out vec2 uv;
layout(location = 4) flat out vec4 kind;
layout(location = 5) flat out vec4 rect;

void main() {
    // Two triangles: (0,0) (1,0) (1,1) and (0,0) (1,1) (0,1).
    const vec2 corners[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1));
    gui_pos = in_rect.xy + corners[gl_VertexIndex] * in_rect.zw;
    color = in_color;
    clip = in_clip;
    uv = mix(in_uv.xy, in_uv.zw, corners[gl_VertexIndex]);
    kind = in_kind;
    rect = in_rect;
    gl_Position = to_clip * vec4(gui_pos, 0.0, 1.0);
}
