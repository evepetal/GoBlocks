// GPU side of the 3D view. See renderer.hpp for the overview.
#include "renderer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "engine/characters/body_skin.hpp"
#include "materials.hpp"

// SPIR-V compiled from shaders/*.vert and *.frag at build time (see
// engine/render/CMakeLists.txt); each header defines one uint32_t array.
#include "shaders/grid.frag.h"
#include "shaders/grid.vert.h"
#include "shaders/gui.frag.h"
#include "shaders/gui.vert.h"
#include "shaders/part.frag.h"
#include "shaders/particle.frag.h"
#include "shaders/particle.vert.h"
#include "shaders/part.vert.h"
#include "shaders/shadow.frag.h"
#include "shaders/shadow.vert.h"
#include "shaders/skinned.vert.h"
#include "shaders/skinned_shadow.vert.h"
#include "shaders/sky.frag.h"
#include "shaders/sky.vert.h"

namespace goblocks::render {

namespace {

// One mesh vertex, read by part.vert per vertex.
struct MeshVertex {
    Vec3 position;  // unit box -0.5..0.5 for shapes, studs for own meshes
    Vec3 normal;
    Vec3 color;     // multiplies the part colour: white for shapes, the face colour for unions
    float uv[2];    // the mesh's texture coordinates; 0, 0 for meshes without them
};

std::vector<MeshVertex> to_vertices(const geometry::Mesh& m) {
    std::vector<MeshVertex> out;
    out.reserve(m.positions.size());
    for (size_t v = 0; v < m.positions.size(); ++v) {
        const goblocks::Vector3 p = m.positions[v], n = m.normals[v];
        const Color3 c = v < m.colors.size() ? m.colors[v] : Color3{1, 1, 1};
        const goblocks::Vector2 t = v < m.uvs.size() ? m.uvs[v] : goblocks::Vector2{};
        out.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z}, {c.r, c.g, c.b}, {t.x, t.y}});
    }
    return out;
}

// One skin vertex, read by skinned.vert: a MeshVertex followed by the
// bones that pull it and how hard (see characters::Influence).
struct SkinVertex {
    MeshVertex base;
    uint8_t bones[4];  // indices into the skin's bones; unused slots have weight 0
    float weights[4];
};
static_assert(sizeof(SkinVertex) == sizeof(MeshVertex) + 20, "skinned.vert expects no padding");
static_assert(characters::kMaxInfluences == 4, "skinned.vert reads four influences per vertex");

std::vector<SkinVertex> to_skin_vertices(const characters::BodySkin& skin) {
    const std::vector<MeshVertex> base = to_vertices(skin.mesh);
    std::vector<SkinVertex> out(base.size());
    for (size_t v = 0; v < base.size(); ++v) {
        out[v].base = base[v];
        for (int i = 0; i < 4; ++i) {
            const characters::Influence in = v < skin.influences.size() ? skin.influences[v][i]
                                                                        : characters::Influence{0, i == 0 ? 1.0f : 0.0f};
            out[v].bones[i] = in.bone;
            out[v].weights[i] = in.weight;
        }
    }
    return out;
}

// One per part, read by part.vert as per-instance vertex attributes.
struct PartInstance {
    float row0[4], row1[4], row2[4];  // rotation rows, position in w
    float size[4];                    // render size, w = top mark
    float color[4];                   // sRGB, a = opacity
    float material[4];                // pattern, scale, contrast, roughness
    float extra[4];                   // specular, emissive, reflectance, first bone (skinned parts)
    float maps[4];                    // SurfaceTextures layers: colour, normal, roughness, metalness; -1 none
    float surface[4];                 // studs per tile (0: mesh UVs), Enum.AlphaMode, pixelated (1/0), unused
    float tint[4];                    // SurfaceAppearance.Color, sRGB; unused w
};
static_assert(sizeof(PartInstance) == 10 * 16, "part.vert expects ten vec4 attributes");
static_assert(sizeof(ParticleQuad) == 4 * 16, "particle.vert expects four vec4 attributes");

// first_bone: where a skinned part's bone moves start in this frame's bone
// buffer (in bones, not bytes); 0 for every other part. A float holds it
// exactly up to 2^24 bones, far more than a frame uploads.
// layers: where the part's maps are in the SurfaceTextures array, -1 for
// none (all -1 for a part without a MaterialVariant).
PartInstance make_instance(const PartDraw& d, const std::array<float, 4>& layers, uint32_t first_bone = 0) {
    const MaterialLook& m = material_look(d.material);
    const auto& r = d.rotation;
    PartInstance p{};
    const float rows[3][4] = {{r[0], r[1], r[2], d.position.x},
                              {r[3], r[4], r[5], d.position.y},
                              {r[6], r[7], r[8], d.position.z}};
    std::memcpy(p.row0, rows[0], sizeof p.row0);
    std::memcpy(p.row1, rows[1], sizeof p.row1);
    std::memcpy(p.row2, rows[2], sizeof p.row2);
    // Own meshes and skins are already in studs, so they are drawn unscaled.
    const bool studs = d.mesh || d.skin;
    const float size[4] = {studs ? 1 : d.size.x, studs ? 1 : d.size.y, studs ? 1 : d.size.z, float(d.mark)};
    std::memcpy(p.size, size, sizeof size);
    const float color[4] = {d.color.x, d.color.y, d.color.z, std::min(1.0f - d.transparency, m.min_alpha)};
    std::memcpy(p.color, color, sizeof color);
    const float mat[4] = {float(m.pattern), m.scale, m.contrast, m.roughness};
    std::memcpy(p.material, mat, sizeof mat);
    const float extra[4] = {m.specular, m.emissive, d.reflectance, float(first_bone)};
    std::memcpy(p.extra, extra, sizeof extra);
    std::memcpy(p.maps, layers.data(), sizeof p.maps);
    if (d.surface) {
        const SurfaceMaps& m = *d.surface;
        const float surface[4] = {m.studs_per_tile, float(m.alpha_mode), m.pixelated ? 1.0f : 0.0f, 0};
        const float tint[4] = {m.tint.x, m.tint.y, m.tint.z, 0};
        std::memcpy(p.surface, surface, sizeof surface);
        std::memcpy(p.tint, tint, sizeof tint);
    } else {
        p.surface[0] = 1;
        p.surface[1] = 3;  // Opaque
    }
    return p;
}

struct Vec4 {
    float x, y, z, w;
};

// One interface rectangle, read by gui.vert as per-instance attributes.
struct GuiInstance {
    float rect[4];   // x, y, width, height in GUI pixels
    float color[4];  // sRGB, a = opacity
    float clip[4];   // x0, y0, x1, y1 in GUI pixels
    float uv[4];     // texture u0, v0, u1, v1 for letters and images
    float kind[4];   // x: 0 filled, 1 letter, 2 image; y: corner radius; z: ring width;
                     // w: 1 + the slot of its gradient (GuiGradientSlots), 0 for none
};

// One UIGradient, as gui.frag reads it (its layout is described there). The
// gradients ride in the quad buffer, after every quad, so there is still
// one buffer to grow and upload; each takes the room of 7 quads.
constexpr size_t kGradientKeys = 20;  // the most keypoints a sequence can have
struct GuiGradientSlots {
    Vec4 v[35];  // 33 used, 2 to fill the 7 quads
};
static_assert(sizeof(GuiGradientSlots) == 7 * sizeof(GuiInstance), "a gradient fills whole quad slots");
constexpr size_t kSlotsPerGradient = 7;

GuiGradientSlots make_gui_gradient(const gui::GuiGradient& g) {
    GuiGradientSlots s{};
    Vec4* v = s.v;
    const float turn = g.rotation * 3.14159265f / 180;
    const size_t colors = std::min(g.color.keys.size(), kGradientKeys);
    const size_t numbers = std::min(g.transparency.keys.size(), kGradientKeys);
    v[0] = {g.box.x, g.box.y, g.box.w, g.box.h};
    v[1] = {std::cos(turn), std::sin(turn), g.offset.x, g.offset.y};
    // An empty sequence reads as plain white, fully opaque.
    v[2] = {float(std::max<size_t>(colors, 1)), float(std::max<size_t>(numbers, 1)), 0, 0};
    v[3] = {0, 1, 1, 1};
    for (size_t k = 0; k < colors; ++k) {
        const auto& c = g.color.keys[k];
        v[3 + k] = {c.time, c.value.r, c.value.g, c.value.b};
    }
    for (size_t k = 0; k < numbers; ++k) {
        const auto& t = g.transparency.keys[k];
        Vec4& pair = v[23 + k / 2];
        (k % 2 ? pair.z : pair.x) = t.time;
        (k % 2 ? pair.w : pair.y) = t.value;
    }
    return s;
}

// first_gradient: the slot where this quad's list's gradients start.
GuiInstance make_gui_instance(const gui::GuiQuad& q, size_t first_gradient) {
    return {{q.rect.x, q.rect.y, q.rect.w, q.rect.h},
            {q.r, q.g, q.b, q.a},
            {q.clip.x, q.clip.y, q.clip.right(), q.clip.bottom()},
            {q.u0, q.v0, q.u1, q.v1},
            {q.image ? 2.0f : q.textured ? 1.0f : 0.0f, q.radius, q.ring,
             q.gradient ? float(first_gradient + (q.gradient - 1) * kSlotsPerGradient + 1) : 0.0f}};
}

// Uniform blocks, laid out as std140 in the shaders (vec4s and a mat4 only,
// so there is no padding to get wrong).
// SkyParams in common.glsl: what the sky and the air depend on.
struct SkyParams {
    Vec4 sun, moon, misc, air, air_color, air_decay, fog_color, fog_range;
};
struct SkyUniforms {
    Vec4 right, up, look;
    SkyParams sky;
};
struct LightUniforms {
    Vec4 sun, light_color, ambient, outdoor_ambient, shift_top, shift_bottom, camera;
    Mat4 shadow;         // world to shadow map
    Vec4 shadow_params;  // on, studs per texel, 1 / depth range, shadow distance
    SkyParams sky;
};
struct GridUniforms {
    Mat4 view_projection;
    Vec4 bounds, height;
};

// How far the grid floats above the baseplate. Big enough to beat depth
// precision at the distance the grid fades out (shaders/grid.frag), too
// small to see.
constexpr float kGridLift = 0.04f;

Vec4 v4(Vec3 v, float w) { return {v.x, v.y, v.z, w}; }

// A world point through a view-projection matrix, before the divide by w
// (w tells whether it is in front of the camera).
Vec4 clip_point(const Mat4& m, Vec3 p) {
    auto row = [&](int r) { return m.m[r] * p.x + m.m[4 + r] * p.y + m.m[8 + r] * p.z + m.m[12 + r]; };
    return {row(0), row(1), row(2), row(3)};
}

// The distance the sky writes into the scene image's alpha (kSkyDistance in
// shaders/common.glsl).
constexpr float kSkyDistance = 60000.0f;
Vec3 vec(goblocks::Vector3 v) { return {v.x, v.y, v.z}; }

SkyParams sky_params(const SceneLighting& l) {
    const SceneAtmosphere& a = l.atmosphere;
    constexpr float kRadians = kPi / 180;
    // StarCount over the sky's solid angle, per square of sky.frag's cells
    // (120 to half a cube face).
    constexpr float kStarArea = 4 * kPi * 120 * 120;
    return {v4(l.sun, l.sun_angular_size * kRadians),
            v4(l.moon, l.moon_angular_size * kRadians),
            {l.day, float(l.star_count) / kStarArea, l.exposure, l.celestial_bodies ? 1.0f : 0.0f},
            {a.density, a.offset, a.haze, a.glare},
            v4(a.color, l.has_atmosphere ? 1.0f : 0.0f),
            v4(a.decay, a.start_distance),
            v4(l.fog_color, l.fog ? 1.0f : 0.0f),
            {l.fog_start, l.fog_end, 0, 0}};
}

}  // namespace

Mat4 screen_to_clip(float gui_w, float gui_h) {
    // x right, y down on screen, so y flips; depth 0 (the far plane with
    // reversed depth, which the screen pipeline does not test).
    Mat4 m;
    m.at(0, 0) = 2 / gui_w;
    m.at(0, 3) = -1;
    m.at(1, 1) = -2 / gui_h;
    m.at(1, 3) = 1;
    m.at(2, 2) = 0;
    return m;
}

bool world_gui_to_clip(const gui::WorldGui& w, const Mat4& view_projection, float gui_w, float gui_h, Mat4* out) {
    if (!w.billboard) {
        // Canvas (x, y) to the world, then on through the camera.
        Mat4 canvas;
        const Vec3 ax = vec(w.axis_x), ay = vec(w.axis_y), o = vec(w.origin);
        canvas.at(0, 0) = ax.x, canvas.at(1, 0) = ax.y, canvas.at(2, 0) = ax.z;
        canvas.at(0, 1) = ay.x, canvas.at(1, 1) = ay.y, canvas.at(2, 1) = ay.z;
        canvas.at(0, 3) = o.x, canvas.at(1, 3) = o.y, canvas.at(2, 3) = o.z;
        *out = view_projection * canvas;
        return true;
    }
    // A billboard is flat on the screen around its projected anchor, at
    // the anchor's depth: one canvas pixel per GUI pixel. Written in clip
    // space (before the divide by w), so the anchor's w scales the steps.
    const Vec3 a3 = vec(w.anchor);
    const Mat4& vp = view_projection;
    float clip[4];
    for (int r = 0; r < 4; ++r) clip[r] = vp.at(r, 0) * a3.x + vp.at(r, 1) * a3.y + vp.at(r, 2) * a3.z + vp.at(r, 3);
    if (clip[3] <= 0) return false;  // behind the camera
    Mat4 m;
    m.at(0, 0) = 2 * clip[3] / gui_w;
    m.at(1, 1) = -2 * clip[3] / gui_h;
    m.at(2, 2) = 0;
    m.at(3, 3) = 0;
    m.at(0, 3) = clip[0] - m.at(0, 0) * w.pivot.x;
    m.at(1, 3) = clip[1] - m.at(1, 1) * w.pivot.y;
    m.at(2, 3) = clip[2];
    m.at(3, 3) = clip[3];
    *out = m;
    return true;
}

SDL_GPUShader* Renderer::shader(const unsigned char* code, size_t size, SDL_GPUShaderStage stage,
                                Uint32 uniform_buffers, Uint32 samplers, std::string* error,
                                Uint32 storage_buffers) {
    SDL_GPUShaderCreateInfo info{};
    info.code = code;
    info.code_size = size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = stage;
    info.num_uniform_buffers = uniform_buffers;
    info.num_samplers = samplers;
    info.num_storage_buffers = storage_buffers;
    SDL_GPUShader* s = SDL_CreateGPUShader(device_, &info);
    if (!s && error) *error = std::string("could not create a shader: ") + SDL_GetError();
    return s;
}

bool Renderer::init(SDL_GPUDevice* device, std::string* error) {
    if (!(SDL_GetGPUShaderFormats(device) & SDL_GPU_SHADERFORMAT_SPIRV)) {
        // Metal and D3D12 builds will get shaders translated from the same
        // SPIR-V (SDL_shadercross) when those platforms are built.
        if (error) *error = "the 3D view needs a Vulkan GPU driver for now";
        return false;
    }
    device_ = device;

    // Depth and multisampling: take the best the GPU offers. Reversed depth
    // (render_math.hpp) only pays off in a float format; in the 24-bit
    // fallback it is neither better nor worse than ordinary depth.
    depth_format_ = SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                                 SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
                        ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                        : SDL_GPU_TEXTUREFORMAT_D24_UNORM;
    samples_ = SDL_GPUTextureSupportsSampleCount(device, PostEffectPasses::kSceneFormat, SDL_GPU_SAMPLECOUNT_4) &&
                       SDL_GPUTextureSupportsSampleCount(device, depth_format_, SDL_GPU_SAMPLECOUNT_4)
                   ? SDL_GPU_SAMPLECOUNT_4
                   : SDL_GPU_SAMPLECOUNT_1;

    auto bytes = [](const uint32_t* words) { return reinterpret_cast<const unsigned char*>(words); };
    SDL_GPUShader* sky_vs = shader(bytes(kSkyVert), sizeof kSkyVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, error);
    SDL_GPUShader* sky_fs = shader(bytes(kSkyFrag), sizeof kSkyFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, error);
    SDL_GPUShader* part_vs = shader(bytes(kPartVert), sizeof kPartVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, error);
    SDL_GPUShader* part_fs = shader(bytes(kPartFrag), sizeof kPartFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 3, error);
    SDL_GPUShader* grid_vs = shader(bytes(kGridVert), sizeof kGridVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, error);
    SDL_GPUShader* grid_fs = shader(bytes(kGridFrag), sizeof kGridFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, error);
    SDL_GPUShader* shadow_vs = shader(bytes(kShadowVert), sizeof kShadowVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, error);
    SDL_GPUShader* shadow_fs = shader(bytes(kShadowFrag), sizeof kShadowFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, error);
    SDL_GPUShader* skin_vs =
        shader(bytes(kSkinnedVert), sizeof kSkinnedVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, error, 1);
    SDL_GPUShader* skin_shadow_vs =
        shader(bytes(kSkinned_shadowVert), sizeof kSkinned_shadowVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, error, 1);
    SDL_GPUShader* gui_vs = shader(bytes(kGuiVert), sizeof kGuiVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, error);
    SDL_GPUShader* gui_fs = shader(bytes(kGuiFrag), sizeof kGuiFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1, error, 1);
    SDL_GPUShader* particle_vs =
        shader(bytes(kParticleVert), sizeof kParticleVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, 0, error);
    SDL_GPUShader* particle_fs =
        shader(bytes(kParticleFrag), sizeof kParticleFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, error);
    bool shaders_ok_post = true;  // set false if the post-effect passes fail
    const bool shaders_ok = sky_vs && sky_fs && part_vs && part_fs && grid_vs && grid_fs && shadow_vs && shadow_fs &&
                            skin_vs && skin_shadow_vs && gui_vs && gui_fs && particle_vs && particle_fs;

    // The shadow map must be both a depth target and sampled.
    shadow_format_ = SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                                  SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET |
                                                      SDL_GPU_TEXTUREUSAGE_SAMPLER)
                         ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                         : SDL_GPU_TEXTUREFORMAT_D16_UNORM;

    // The scene image holds each pixel's distance in alpha (post_effects.hpp),
    // so blended draws (see-through parts, the grid) mix colour by their
    // alpha but leave the stored alpha as it was.
    SDL_GPUColorTargetDescription opaque_target{};
    opaque_target.format = PostEffectPasses::kSceneFormat;
    SDL_GPUColorTargetDescription blend_target = opaque_target;
    blend_target.blend_state.enable_blend = true;
    blend_target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    blend_target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend_target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    blend_target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    blend_target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    blend_target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    // The interface is blended normally onto the finished 8-bit picture.
    SDL_GPUColorTargetDescription gui_target = blend_target;
    gui_target.format = kColorFormat;
    gui_target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    gui_target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;

    auto base_info = [&](SDL_GPUShader* vs, SDL_GPUShader* fs, const SDL_GPUColorTargetDescription* target) {
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader = vs;
        p.fragment_shader = fs;
        p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        p.multisample_state.sample_count = samples_;
        p.target_info.color_target_descriptions = target;
        p.target_info.num_color_targets = 1;
        p.target_info.depth_stencil_format = depth_format_;
        p.target_info.has_depth_stencil_target = true;
        p.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        p.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        p.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
        return p;
    };

    if (shaders_ok) {
        // Sky: behind everything, no depth.
        SDL_GPUGraphicsPipelineCreateInfo sky = base_info(sky_vs, sky_fs, &opaque_target);
        sky_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &sky);

        // Parts: unit mesh per vertex, PartInstance per instance.
        SDL_GPUVertexBufferDescription buffers[2]{};
        buffers[0].slot = 0;
        buffers[0].pitch = sizeof(MeshVertex);
        buffers[0].input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
        buffers[1].slot = 1;
        buffers[1].pitch = sizeof(PartInstance);
        buffers[1].input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
        SDL_GPUVertexAttribute attrs[14]{};
        attrs[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
        attrs[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, sizeof(Vec3)};
        for (Uint32 i = 0; i < 7; ++i) attrs[2 + i] = {2 + i, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, i * 16};
        attrs[9] = {9, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 2 * sizeof(Vec3)};
        // The surface maps' two vec4s come after the bones and weights'
        // locations (10, 11), which the skinned pipelines use.
        attrs[10] = {12, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, Uint32(offsetof(PartInstance, maps))};
        attrs[11] = {13, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, Uint32(offsetof(PartInstance, surface))};
        attrs[12] = {14, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, Uint32(offsetof(MeshVertex, uv))};
        attrs[13] = {15, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, Uint32(offsetof(PartInstance, tint))};
        SDL_GPUGraphicsPipelineCreateInfo part = base_info(part_vs, part_fs, &opaque_target);
        part.vertex_input_state.vertex_buffer_descriptions = buffers;
        part.vertex_input_state.num_vertex_buffers = 2;
        part.vertex_input_state.vertex_attributes = attrs;
        part.vertex_input_state.num_vertex_attributes = 14;
        part.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
        // The camera's depth is reversed (near is 1, far is 0; see
        // perspective() in render_math.hpp), so the nearer surface is the
        // one with the greater depth. The blended and skinned pipelines
        // below copy this one.
        part.depth_stencil_state.enable_depth_test = true;
        part.depth_stencil_state.enable_depth_write = true;
        part.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;
        part_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &part);

        // Transparent parts: blended, tested against but not written to depth.
        SDL_GPUGraphicsPipelineCreateInfo blend = part;
        blend.target_info.color_target_descriptions = &blend_target;
        blend.depth_stencil_state.enable_depth_write = false;
        part_blend_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &blend);

        // Grid: blended onto the baseplate's top. render() lifts its plane a
        // hair above the top face so it wins the depth test there.
        SDL_GPUGraphicsPipelineCreateInfo grid = base_info(grid_vs, grid_fs, &blend_target);
        grid.depth_stencil_state.enable_depth_test = true;
        grid.depth_stencil_state.enable_depth_write = false;
        grid.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;  // reversed depth
        grid_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &grid);

        // Shadow casters: the part vertex layout, position only, depth only.
        // Both faces are drawn (thin parts have no inside to rely on), and
        // the depth is pushed back a little, more on steep slopes, so lit
        // surfaces do not shadow themselves.
        SDL_GPUVertexAttribute shadow_attrs[5] = {attrs[0], attrs[2], attrs[3], attrs[4], attrs[5]};
        SDL_GPUGraphicsPipelineCreateInfo sh{};
        sh.vertex_shader = shadow_vs;
        sh.fragment_shader = shadow_fs;
        sh.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        sh.vertex_input_state = part.vertex_input_state;
        sh.vertex_input_state.vertex_attributes = shadow_attrs;
        sh.vertex_input_state.num_vertex_attributes = 5;
        sh.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        sh.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        sh.rasterizer_state.enable_depth_bias = true;
        sh.rasterizer_state.depth_bias_constant_factor = 2.0f;
        sh.rasterizer_state.depth_bias_slope_factor = 2.0f;
        // The shadow map keeps ordinary depth (nearer the sun is less): its
        // view is orthographic, so its depth is already spread evenly.
        sh.depth_stencil_state.enable_depth_test = true;
        sh.depth_stencil_state.enable_depth_write = true;
        sh.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
        sh.target_info.depth_stencil_format = shadow_format_;
        sh.target_info.has_depth_stencil_target = true;
        shadow_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &sh);

        // Skinned parts: the part layout with a SkinVertex per vertex, which
        // adds the bones (location 10) and weights (11). Otherwise the same
        // three pipelines as above, with the skinning vertex shaders.
        SDL_GPUVertexBufferDescription skin_buffers[2] = {buffers[0], buffers[1]};
        skin_buffers[0].pitch = sizeof(SkinVertex);
        SDL_GPUVertexAttribute skin_attrs[16]{};
        for (int i = 0; i < 10; ++i) skin_attrs[i] = attrs[i];
        for (int i = 10; i < 14; ++i) skin_attrs[i + 2] = attrs[i];
        skin_attrs[10] = {10, 0, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4, Uint32(offsetof(SkinVertex, bones))};
        skin_attrs[11] = {11, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, Uint32(offsetof(SkinVertex, weights))};
        SDL_GPUGraphicsPipelineCreateInfo skin = part;
        skin.vertex_shader = skin_vs;
        skin.vertex_input_state.vertex_buffer_descriptions = skin_buffers;
        skin.vertex_input_state.vertex_attributes = skin_attrs;
        skin.vertex_input_state.num_vertex_attributes = 16;
        skin_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &skin);
        SDL_GPUGraphicsPipelineCreateInfo skin_blend = skin;
        skin_blend.target_info.color_target_descriptions = &blend_target;
        skin_blend.depth_stencil_state.enable_depth_write = false;
        skin_blend_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &skin_blend);
        // The shadow version reads position, normal (skin_vertex bends it
        // too), the transform rows, the first bone, bones and weights.
        SDL_GPUVertexAttribute skin_shadow_attrs[8] = {skin_attrs[0], skin_attrs[1], skin_attrs[2],  skin_attrs[3],
                                                       skin_attrs[4], skin_attrs[8], skin_attrs[10], skin_attrs[11]};
        SDL_GPUGraphicsPipelineCreateInfo skin_shadow = sh;
        skin_shadow.vertex_shader = skin_shadow_vs;
        skin_shadow.vertex_input_state.vertex_buffer_descriptions = skin_buffers;
        skin_shadow.vertex_input_state.vertex_attributes = skin_shadow_attrs;
        skin_shadow.vertex_input_state.num_vertex_attributes = 8;
        skin_shadow_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &skin_shadow);

        // Interface: one GuiInstance per instance and no mesh (gui.vert
        // makes the corners), blended onto the finished picture after the
        // post effects, so blur and bloom never touch it.
        SDL_GPUVertexBufferDescription gui_buffer{};
        gui_buffer.slot = 0;
        gui_buffer.pitch = sizeof(GuiInstance);
        gui_buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
        SDL_GPUVertexAttribute gui_attrs[5]{};
        for (Uint32 i = 0; i < 5; ++i) gui_attrs[i] = {i, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, i * 16};
        SDL_GPUGraphicsPipelineCreateInfo gui = base_info(gui_vs, gui_fs, &gui_target);
        gui.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
        gui.target_info.has_depth_stencil_target = false;
        gui.vertex_input_state.vertex_buffer_descriptions = &gui_buffer;
        gui.vertex_input_state.num_vertex_buffers = 1;
        gui.vertex_input_state.vertex_attributes = gui_attrs;
        gui.vertex_input_state.num_vertex_attributes = 5;
        gui_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &gui);
        // World interfaces (BillboardGui, SurfaceGui) are part of the scene:
        // drawn into the scene image, so post effects apply to them.
        // AlwaysOnTop ones ignore depth; the rest are tested against the
        // scene's depth, without writing it.
        SDL_GPUGraphicsPipelineCreateInfo world_gui = base_info(gui_vs, gui_fs, &blend_target);
        world_gui.vertex_input_state = gui.vertex_input_state;
        world_gui_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &world_gui);
        SDL_GPUGraphicsPipelineCreateInfo gui_depth = world_gui;
        gui_depth.depth_stencil_state.enable_depth_test = true;
        gui_depth.depth_stencil_state.enable_depth_write = false;
        gui_depth.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER_OR_EQUAL;  // reversed depth
        gui_depth_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &gui_depth);

        // Particles: one ParticleQuad per instance, no mesh (particle.vert
        // makes the corners). Premultiplied blending (particle.frag says
        // why); tested against depth like transparent parts, never written.
        SDL_GPUColorTargetDescription premultiplied = blend_target;
        premultiplied.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        SDL_GPUVertexBufferDescription particle_buffer{};
        particle_buffer.slot = 0;
        particle_buffer.pitch = sizeof(ParticleQuad);
        particle_buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_INSTANCE;
        SDL_GPUVertexAttribute particle_attrs[4]{};
        for (Uint32 i = 0; i < 4; ++i) particle_attrs[i] = {i, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, i * 16};
        SDL_GPUGraphicsPipelineCreateInfo particle = base_info(particle_vs, particle_fs, &premultiplied);
        particle.vertex_input_state.vertex_buffer_descriptions = &particle_buffer;
        particle.vertex_input_state.num_vertex_buffers = 1;
        particle.vertex_input_state.vertex_attributes = particle_attrs;
        particle.vertex_input_state.num_vertex_attributes = 4;
        particle.depth_stencil_state.enable_depth_test = true;
        particle.depth_stencil_state.enable_depth_write = false;
        particle.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_GREATER;  // reversed depth
        particle_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &particle);
    }
    // The post effects draw with the sky's full-screen triangle.
    if (shaders_ok && !post_.init(device, sky_vs, kColorFormat, error)) shaders_ok_post = false;
    for (SDL_GPUShader* s :
         {sky_vs, sky_fs, part_vs, part_fs, grid_vs, grid_fs, shadow_vs, shadow_fs, skin_vs, skin_shadow_vs, gui_vs,
          gui_fs, particle_vs, particle_fs})
        if (s) SDL_ReleaseGPUShader(device, s);
    if (!sky_pipeline_ || !part_pipeline_ || !part_blend_pipeline_ || !grid_pipeline_ || !shadow_pipeline_ ||
        !skin_pipeline_ || !skin_blend_pipeline_ || !skin_shadow_pipeline_ || !gui_pipeline_ ||
        !world_gui_pipeline_ || !gui_depth_pipeline_ || !shaders_ok_post || !particle_pipeline_) {
        if (error && error->empty()) *error = std::string("could not create the 3D pipelines: ") + SDL_GetError();
        release();
        return false;
    }

    // The sampler compares a looked-up depth with the map in hardware and
    // filters the 2x2 results, which is what sampler2DShadow in part.frag
    // expects. Outside the map, clamping keeps lookups on the edge.
    SDL_GPUSamplerCreateInfo si{};
    si.min_filter = SDL_GPU_FILTER_LINEAR;
    si.mag_filter = SDL_GPU_FILTER_LINEAR;
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    si.enable_compare = true;
    si.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    shadow_sampler_ = SDL_CreateGPUSampler(device, &si);
    // The glyph atlas: one 8-bit channel, filtered linearly, filled from
    // the GlyphAtlas when text first needs it.
    SDL_GPUTextureCreateInfo ai{};
    ai.type = SDL_GPU_TEXTURETYPE_2D;
    ai.format = SDL_GPU_TEXTUREFORMAT_R8_UNORM;
    ai.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ai.width = ai.height = Uint32(gui::GlyphAtlas::kSize);
    ai.layer_count_or_depth = 1;
    ai.num_levels = 1;
    glyph_atlas_ = SDL_CreateGPUTexture(device, &ai);
    SDL_GPUSamplerCreateInfo gs{};
    gs.min_filter = gs.mag_filter = SDL_GPU_FILTER_LINEAR;
    gs.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    gs.address_mode_u = gs.address_mode_v = gs.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    glyph_sampler_ = SDL_CreateGPUSampler(device, &gs);
    if (!shadow_sampler_ || !glyph_atlas_ || !glyph_sampler_ || !ensure_shadow_map() ||
        !surface_textures_.init(device)) {
        if (error) *error = std::string("could not create the shadow map: ") + SDL_GetError();
        release();
        return false;
    }

    // All five shape meshes share one vertex and one index buffer.
    // Each is the shared geometry builder's mesh at size 1, which the vertex
    // shader scales by the part's render size.
    std::vector<MeshVertex> vertices;
    std::vector<uint32_t> indices;
    for (int s = 0; s < kPartShapeCount; ++s) {
        const geometry::Mesh m = geometry::make_part_mesh(PartShape(s), goblocks::Vector3{1, 1, 1});
        shapes_[s] = {Uint32(indices.size()), Uint32(m.indices.size()), Sint32(vertices.size())};
        for (MeshVertex v : to_vertices(m)) {
            v.color = {1, 1, 1};  // shapes take the part colour alone
            vertices.push_back(v);
        }
        indices.insert(indices.end(), m.indices.begin(), m.indices.end());
    }
    const Uint32 vbytes = Uint32(vertices.size() * sizeof(MeshVertex)), ibytes = Uint32(indices.size() * 4);
    SDL_GPUBufferCreateInfo vb{SDL_GPU_BUFFERUSAGE_VERTEX, vbytes, 0};
    SDL_GPUBufferCreateInfo ib{SDL_GPU_BUFFERUSAGE_INDEX, ibytes, 0};
    mesh_vertices_ = SDL_CreateGPUBuffer(device, &vb);
    mesh_indices_ = SDL_CreateGPUBuffer(device, &ib);
    SDL_GPUTransferBufferCreateInfo tb{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, vbytes + ibytes, 0};
    SDL_GPUTransferBuffer* upload = SDL_CreateGPUTransferBuffer(device, &tb);
    if (!mesh_vertices_ || !mesh_indices_ || !upload) {
        if (error) *error = std::string("could not create mesh buffers: ") + SDL_GetError();
        if (upload) SDL_ReleaseGPUTransferBuffer(device, upload);
        release();
        return false;
    }
    auto* dst = static_cast<unsigned char*>(SDL_MapGPUTransferBuffer(device, upload, false));
    if (!dst) {
        if (error) *error = std::string("could not upload meshes: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device, upload);
        release();
        return false;
    }
    std::memcpy(dst, vertices.data(), vbytes);
    std::memcpy(dst + vbytes, indices.data(), ibytes);
    SDL_UnmapGPUTransferBuffer(device, upload);
    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src{upload, 0};
    SDL_GPUBufferRegion region{mesh_vertices_, 0, vbytes};
    SDL_UploadToGPUBuffer(copy, &src, &region, false);
    src.offset = vbytes;
    region = {mesh_indices_, 0, ibytes};
    SDL_UploadToGPUBuffer(copy, &src, &region, false);
    SDL_EndGPUCopyPass(copy);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, upload);  // SDL keeps it alive until the copy finishes
    return true;
}

// Creates a vertex and an index buffer and records their upload into copy.
// Returns false, with both left null, when the GPU is out of memory.
bool Renderer::upload_mesh_buffers(SDL_GPUCopyPass* copy, const void* vertices, Uint32 vbytes,
                                   const uint32_t* indices, Uint32 ibytes, SDL_GPUBuffer** vertex_buffer,
                                   SDL_GPUBuffer** index_buffer) {
    if (vbytes == 0 || ibytes == 0) return false;
    SDL_GPUBufferCreateInfo vb{SDL_GPU_BUFFERUSAGE_VERTEX, vbytes, 0};
    SDL_GPUBufferCreateInfo ib{SDL_GPU_BUFFERUSAGE_INDEX, ibytes, 0};
    SDL_GPUTransferBufferCreateInfo tb{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, vbytes + ibytes, 0};
    *vertex_buffer = SDL_CreateGPUBuffer(device_, &vb);
    *index_buffer = SDL_CreateGPUBuffer(device_, &ib);
    SDL_GPUTransferBuffer* upload = SDL_CreateGPUTransferBuffer(device_, &tb);
    auto* dst = upload ? static_cast<unsigned char*>(SDL_MapGPUTransferBuffer(device_, upload, false)) : nullptr;
    if (!*vertex_buffer || !*index_buffer || !dst) {
        if (upload) SDL_ReleaseGPUTransferBuffer(device_, upload);
        if (*vertex_buffer) SDL_ReleaseGPUBuffer(device_, *vertex_buffer), *vertex_buffer = nullptr;
        if (*index_buffer) SDL_ReleaseGPUBuffer(device_, *index_buffer), *index_buffer = nullptr;
        return false;
    }
    std::memcpy(dst, vertices, vbytes);
    std::memcpy(dst + vbytes, indices, ibytes);
    SDL_UnmapGPUTransferBuffer(device_, upload);
    SDL_GPUTransferBufferLocation src{upload, 0};
    SDL_GPUBufferRegion region{*vertex_buffer, 0, vbytes};
    SDL_UploadToGPUBuffer(copy, &src, &region, false);
    src.offset = vbytes;
    region = {*index_buffer, 0, ibytes};
    SDL_UploadToGPUBuffer(copy, &src, &region, false);
    SDL_ReleaseGPUTransferBuffer(device_, upload);  // freed once the copy is done
    return true;
}

void Renderer::upload_own_mesh(SDL_GPUCopyPass* copy, const std::shared_ptr<const geometry::Mesh>& mesh) {
    OwnMesh& own = own_meshes_[mesh.get()];
    own.used = true;
    if (own.vertices) return;  // uploaded on an earlier frame
    own.keep = mesh;            // the pointer is the key, so keep it alive
    const std::vector<MeshVertex> vertices = to_vertices(*mesh);
    // Out of GPU memory: skip this mesh (it is tried again next frame).
    if (upload_mesh_buffers(copy, vertices.data(), Uint32(vertices.size() * sizeof(MeshVertex)),
                            mesh->indices.data(), Uint32(mesh->indices.size() * 4), &own.vertices, &own.indices))
        own.index_count = Uint32(mesh->indices.size());
}

void Renderer::upload_skin_mesh(SDL_GPUCopyPass* copy, const std::shared_ptr<const characters::BodySkin>& skin) {
    SkinMesh& sm = skin_meshes_[skin.get()];
    sm.used = true;
    if (sm.vertices) return;
    sm.keep = skin;
    const std::vector<SkinVertex> vertices = to_skin_vertices(*skin);
    const std::vector<uint32_t>& indices = skin->mesh.indices;
    if (upload_mesh_buffers(copy, vertices.data(), Uint32(vertices.size() * sizeof(SkinVertex)), indices.data(),
                            Uint32(indices.size() * 4), &sm.vertices, &sm.indices))
        sm.index_count = Uint32(indices.size());
}

void Renderer::release_unused_meshes() {
    for (auto it = own_meshes_.begin(); it != own_meshes_.end();) {
        if (it->second.used) {
            it->second.used = false;
            ++it;
            continue;
        }
        // SDL waits for the GPU to finish with a buffer before freeing it.
        if (it->second.vertices) SDL_ReleaseGPUBuffer(device_, it->second.vertices);
        if (it->second.indices) SDL_ReleaseGPUBuffer(device_, it->second.indices);
        it = own_meshes_.erase(it);
    }
    for (auto it = skin_meshes_.begin(); it != skin_meshes_.end();) {
        if (it->second.used) {
            it->second.used = false;
            ++it;
            continue;
        }
        if (it->second.vertices) SDL_ReleaseGPUBuffer(device_, it->second.vertices);
        if (it->second.indices) SDL_ReleaseGPUBuffer(device_, it->second.indices);
        it = skin_meshes_.erase(it);
    }
}

void Renderer::draw_own_mesh(SDL_GPURenderPass* pass, const PartDraw& d, Uint32 instance, Uint32 count) {
    auto it = own_meshes_.find(d.mesh.get());
    if (it == own_meshes_.end() || !it->second.vertices) return;
    SDL_GPUBufferBinding bufs[2] = {{it->second.vertices, 0}, {instances_, 0}};
    SDL_GPUBufferBinding ib{it->second.indices, 0};
    SDL_BindGPUVertexBuffers(pass, 0, bufs, 2);
    SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(pass, it->second.index_count, count, 0, 0, instance);
}

// Draws count instances of d's skin; expects a skinned pipeline and the bone
// buffer to be bound.
void Renderer::draw_skin_mesh(SDL_GPURenderPass* pass, const PartDraw& d, Uint32 instance, Uint32 count) {
    auto it = skin_meshes_.find(d.skin.get());
    if (it == skin_meshes_.end() || !it->second.vertices) return;
    SDL_GPUBufferBinding bufs[2] = {{it->second.vertices, 0}, {instances_, 0}};
    SDL_GPUBufferBinding ib{it->second.indices, 0};
    SDL_BindGPUVertexBuffers(pass, 0, bufs, 2);
    SDL_BindGPUIndexBuffer(pass, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
    SDL_DrawGPUIndexedPrimitives(pass, it->second.index_count, count, 0, 0, instance);
}

void Renderer::release() {
    if (!device_) return;
    for (auto& [key, own] : own_meshes_) {
        if (own.vertices) SDL_ReleaseGPUBuffer(device_, own.vertices);
        if (own.indices) SDL_ReleaseGPUBuffer(device_, own.indices);
    }
    own_meshes_.clear();
    for (auto& [key, sm] : skin_meshes_) {
        if (sm.vertices) SDL_ReleaseGPUBuffer(device_, sm.vertices);
        if (sm.indices) SDL_ReleaseGPUBuffer(device_, sm.indices);
    }
    skin_meshes_.clear();
    for (SDL_GPUGraphicsPipeline** p : {&sky_pipeline_, &part_pipeline_, &part_blend_pipeline_, &grid_pipeline_,
                                        &shadow_pipeline_, &skin_pipeline_, &skin_blend_pipeline_,
                                        &skin_shadow_pipeline_, &gui_pipeline_, &world_gui_pipeline_, &gui_depth_pipeline_,
                                        &particle_pipeline_})
        if (*p) SDL_ReleaseGPUGraphicsPipeline(device_, *p), *p = nullptr;
    if (shadow_map_) SDL_ReleaseGPUTexture(device_, shadow_map_), shadow_map_ = nullptr;
    if (shadow_sampler_) SDL_ReleaseGPUSampler(device_, shadow_sampler_), shadow_sampler_ = nullptr;
    if (glyph_atlas_) SDL_ReleaseGPUTexture(device_, glyph_atlas_), glyph_atlas_ = nullptr;
    if (glyph_sampler_) SDL_ReleaseGPUSampler(device_, glyph_sampler_), glyph_sampler_ = nullptr;
    for (auto& [id, t] : gui_images_) SDL_ReleaseGPUTexture(device_, t);
    gui_images_.clear();
    glyph_version_ = 0;
    surface_textures_.release();
    for (SDL_GPUBuffer** b :
         {&mesh_vertices_, &mesh_indices_, &instances_, &bones_, &gui_instances_, &particle_instances_})
        if (*b) SDL_ReleaseGPUBuffer(device_, *b), *b = nullptr;
    if (gui_upload_) SDL_ReleaseGPUTransferBuffer(device_, gui_upload_), gui_upload_ = nullptr;
    gui_capacity_ = 0;
    if (particle_upload_) SDL_ReleaseGPUTransferBuffer(device_, particle_upload_), particle_upload_ = nullptr;
    particle_capacity_ = 0;
    if (instance_upload_) SDL_ReleaseGPUTransferBuffer(device_, instance_upload_), instance_upload_ = nullptr;
    if (bone_upload_) SDL_ReleaseGPUTransferBuffer(device_, bone_upload_), bone_upload_ = nullptr;
    bone_capacity_ = 0;
    for (SDL_GPUTexture** t : {&color_, &scene_, &scene_msaa_, &depth_})
        if (*t) SDL_ReleaseGPUTexture(device_, *t), *t = nullptr;
    post_.release();
    instance_capacity_ = 0;
    width_ = height_ = 0;
    device_ = nullptr;
}

bool Renderer::ensure_targets(int width, int height) {
    if (color_ && width == width_ && height == height_) return true;
    for (SDL_GPUTexture** t : {&color_, &scene_, &scene_msaa_, &depth_})
        if (*t) SDL_ReleaseGPUTexture(device_, *t), *t = nullptr;
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.width = Uint32(width);
    info.height = Uint32(height);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.format = kColorFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    color_ = SDL_CreateGPUTexture(device_, &info);
    info.format = PostEffectPasses::kSceneFormat;
    scene_ = SDL_CreateGPUTexture(device_, &info);
    if (samples_ != SDL_GPU_SAMPLECOUNT_1) {
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.sample_count = samples_;
        scene_msaa_ = SDL_CreateGPUTexture(device_, &info);
    }
    info.format = depth_format_;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.sample_count = samples_;
    depth_ = SDL_CreateGPUTexture(device_, &info);
    if (!color_ || !scene_ || !depth_ || (samples_ != SDL_GPU_SAMPLECOUNT_1 && !scene_msaa_) ||
        !post_.ensure_size(width, height)) {
        // Out of memory or a lost device: drop everything and try again next
        // frame, so the view goes blank instead of drawing with a null target.
        for (SDL_GPUTexture** t : {&color_, &scene_, &scene_msaa_, &depth_})
            if (*t) SDL_ReleaseGPUTexture(device_, *t), *t = nullptr;
        width_ = height_ = 0;
        return false;
    }
    width_ = width;
    height_ = height;
    return true;
}

bool Renderer::ensure_shadow_map() {
    if (shadow_map_) return true;
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = shadow_format_;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.width = info.height = Uint32(kShadowMapSize);
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    shadow_map_ = SDL_CreateGPUTexture(device_, &info);
    return shadow_map_ != nullptr;
}

// Parts sorted so equal shapes, then equal union meshes, sit together.
static void sort_for_batching(std::vector<const PartDraw*>& parts) {
    auto order = [](const PartDraw* d) { return d->mesh ? kPartShapeCount : int(d->shape); };
    std::stable_sort(parts.begin(), parts.end(), [&](const PartDraw* a, const PartDraw* b) {
        if (order(a) != order(b)) return order(a) < order(b);
        return std::less<>()(a->mesh.get(), b->mesh.get());  // null for plain shapes, so no effect there
    });
}

// Draws parts sorted by sort_for_batching whose instance records start at
// first_instance: one instanced draw per shape, then one per union mesh.
// Expects the shape meshes and instance buffer to be bound.
void Renderer::draw_batched(SDL_GPURenderPass* pass, const std::vector<const PartDraw*>& parts, Uint32 first_instance) {
    size_t first = 0;
    while (first < parts.size() && !parts[first]->mesh) {
        size_t last = first;
        // A run stops at the first part with its own mesh too: a union reports
        // Block as its shape, so blocks alone would otherwise swallow it.
        while (last < parts.size() && !parts[last]->mesh && parts[last]->shape == parts[first]->shape) ++last;
        const ShapeRange& s = shapes_[int(parts[first]->shape)];
        SDL_DrawGPUIndexedPrimitives(pass, s.index_count, Uint32(last - first), s.first_index, s.vertex_offset,
                                     first_instance + Uint32(first));
        first = last;
    }
    while (first < parts.size()) {
        size_t last = first;
        while (last < parts.size() && parts[last]->mesh == parts[first]->mesh) ++last;
        draw_own_mesh(pass, *parts[first], first_instance + Uint32(first), Uint32(last - first));
        first = last;
    }
}

// Draws skinned parts sorted by skin, whose instance records start at
// first_instance: one instanced draw per skin, since each instance finds its
// own bones. Expects a skinned pipeline and the bone buffer to be bound.
void Renderer::draw_skinned(SDL_GPURenderPass* pass, const std::vector<const PartDraw*>& parts, Uint32 first_instance) {
    size_t first = 0;
    while (first < parts.size()) {
        size_t last = first;
        while (last < parts.size() && parts[last]->skin == parts[first]->skin) ++last;
        draw_skin_mesh(pass, *parts[first], first_instance + Uint32(first), Uint32(last - first));
        first = last;
    }
}

bool Renderer::ensure_bone_capacity(size_t count) {
    if (count <= bone_capacity_) return true;
    size_t cap = std::max<size_t>(256, bone_capacity_);
    while (cap < count) cap *= 2;
    if (bones_) SDL_ReleaseGPUBuffer(device_, bones_);
    if (bone_upload_) SDL_ReleaseGPUTransferBuffer(device_, bone_upload_);
    const Uint32 bytes = Uint32(cap * sizeof(BoneMove));
    SDL_GPUBufferCreateInfo b{SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, bytes, 0};
    SDL_GPUTransferBufferCreateInfo t{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
    bones_ = SDL_CreateGPUBuffer(device_, &b);
    bone_upload_ = SDL_CreateGPUTransferBuffer(device_, &t);
    if (!bones_ || !bone_upload_) {
        if (bones_) SDL_ReleaseGPUBuffer(device_, bones_), bones_ = nullptr;
        if (bone_upload_) SDL_ReleaseGPUTransferBuffer(device_, bone_upload_), bone_upload_ = nullptr;
        bone_capacity_ = 0;
        return false;
    }
    bone_capacity_ = cap;
    return true;
}

bool Renderer::ensure_gui_capacity(size_t count) {
    if (count <= gui_capacity_) return true;
    size_t cap = std::max<size_t>(256, gui_capacity_);
    while (cap < count) cap *= 2;
    if (gui_instances_) SDL_ReleaseGPUBuffer(device_, gui_instances_);
    if (gui_upload_) SDL_ReleaseGPUTransferBuffer(device_, gui_upload_);
    const Uint32 bytes = Uint32(cap * sizeof(GuiInstance));
    // Vertex input for the quads, storage for gui.frag's gradients.
    SDL_GPUBufferCreateInfo b{SDL_GPU_BUFFERUSAGE_VERTEX | SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, bytes, 0};
    SDL_GPUTransferBufferCreateInfo t{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
    gui_instances_ = SDL_CreateGPUBuffer(device_, &b);
    gui_upload_ = SDL_CreateGPUTransferBuffer(device_, &t);
    if (!gui_instances_ || !gui_upload_) {
        if (gui_instances_) SDL_ReleaseGPUBuffer(device_, gui_instances_), gui_instances_ = nullptr;
        if (gui_upload_) SDL_ReleaseGPUTransferBuffer(device_, gui_upload_), gui_upload_ = nullptr;
        gui_capacity_ = 0;
        return false;
    }
    gui_capacity_ = cap;
    return true;
}

bool Renderer::ensure_particle_capacity(size_t count) {
    if (count <= particle_capacity_) return true;
    size_t cap = std::max<size_t>(1024, particle_capacity_);
    while (cap < count) cap *= 2;
    if (particle_instances_) SDL_ReleaseGPUBuffer(device_, particle_instances_);
    if (particle_upload_) SDL_ReleaseGPUTransferBuffer(device_, particle_upload_);
    const Uint32 bytes = Uint32(cap * sizeof(ParticleQuad));
    SDL_GPUBufferCreateInfo b{SDL_GPU_BUFFERUSAGE_VERTEX, bytes, 0};
    SDL_GPUTransferBufferCreateInfo t{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
    particle_instances_ = SDL_CreateGPUBuffer(device_, &b);
    particle_upload_ = SDL_CreateGPUTransferBuffer(device_, &t);
    if (!particle_instances_ || !particle_upload_) {
        if (particle_instances_) SDL_ReleaseGPUBuffer(device_, particle_instances_), particle_instances_ = nullptr;
        if (particle_upload_) SDL_ReleaseGPUTransferBuffer(device_, particle_upload_), particle_upload_ = nullptr;
        particle_capacity_ = 0;
        return false;
    }
    particle_capacity_ = cap;
    return true;
}

bool Renderer::ensure_instance_capacity(size_t count) {
    if (count <= instance_capacity_) return true;
    size_t cap = std::max<size_t>(256, instance_capacity_);
    while (cap < count) cap *= 2;
    if (instances_) SDL_ReleaseGPUBuffer(device_, instances_);
    if (instance_upload_) SDL_ReleaseGPUTransferBuffer(device_, instance_upload_);
    const Uint32 bytes = Uint32(cap * sizeof(PartInstance));
    SDL_GPUBufferCreateInfo b{SDL_GPU_BUFFERUSAGE_VERTEX, bytes, 0};
    SDL_GPUTransferBufferCreateInfo t{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
    instances_ = SDL_CreateGPUBuffer(device_, &b);
    instance_upload_ = SDL_CreateGPUTransferBuffer(device_, &t);
    if (!instances_ || !instance_upload_) {
        if (instances_) SDL_ReleaseGPUBuffer(device_, instances_), instances_ = nullptr;
        if (instance_upload_) SDL_ReleaseGPUTransferBuffer(device_, instance_upload_), instance_upload_ = nullptr;
        instance_capacity_ = 0;
        return false;
    }
    instance_capacity_ = cap;
    return true;
}

SDL_GPUTexture* Renderer::prepare(int width, int height) {
    if (!device_ || width <= 0 || height <= 0) return nullptr;
    return ensure_targets(width, height) ? color_ : nullptr;
}

SDL_GPUTexture* Renderer::render(SDL_GPUCommandBuffer* cmd, int width, int height, const FrameInput& frame) {
    if (!device_ || width <= 0 || height <= 0 || !frame.camera || !frame.parts) return nullptr;
    if (!ensure_targets(width, height)) return nullptr;
    const EditorCamera& cam = *frame.camera;
    const float aspect = float(width) / float(height);
    const Mat4 view_projection = cam.projection(aspect) * cam.view();

    // Opaque parts sorted by shape, so each shape is one instanced draw.
    // Transparent ones go after, farthest first, so blending stacks right.
    // Skinned parts go in lists of their own, drawn with the skinning
    // pipelines and grouped by skin.
    std::vector<const PartDraw*> opaque, transparent, skinned;
    for (const PartDraw& d : frame.parts->opaque) (d.skin ? skinned : opaque).push_back(&d);
    // Parts with their own mesh go last, grouped by mesh, so copies of one
    // union (which share a mesh, see MeshCache) are one instanced draw too.
    sort_for_batching(opaque);
    auto by_skin = [](const PartDraw* a, const PartDraw* b) { return std::less<>()(a->skin.get(), b->skin.get()); };
    std::stable_sort(skinned.begin(), skinned.end(), by_skin);
    // Shadow casters: parts with cast_shadow on, opaque or see-through (the
    // transparency cutoff is applied in scene.cpp), batched the same way.
    std::vector<const PartDraw*> casters, skinned_casters;
    const bool shadows = frame.casters != nullptr;
    if (shadows)
        for (const auto* list : {&frame.casters->opaque, &frame.casters->transparent})
            for (const PartDraw& d : *list)
                if (d.cast_shadow) (d.skin ? skinned_casters : casters).push_back(&d);
    sort_for_batching(casters);
    std::stable_sort(skinned_casters.begin(), skinned_casters.end(), by_skin);
    for (const PartDraw& d : frame.parts->transparent) transparent.push_back(&d);
    const Vec3 eye = cam.position();
    std::sort(transparent.begin(), transparent.end(), [&](const PartDraw* a, const PartDraw* b) {
        return length(a->position - eye) > length(b->position - eye);
    });

    // Bone moves: every skinned instance record (each skinned part in each
    // list it is drawn from) gets its own run of them in the bone buffer.
    size_t bone_count = 0;
    for (const auto* list : {&transparent, &skinned, &skinned_casters})
        for (const PartDraw* d : *list)
            if (d->skin) bone_count += d->bone_moves.size();
    auto* bone_dst = bone_count > 0 && ensure_bone_capacity(bone_count)
                         ? static_cast<BoneMove*>(SDL_MapGPUTransferBuffer(device_, bone_upload_, true))
                         : nullptr;
    if (!bone_dst) {  // nothing to bend, or out of memory: skip skinned parts this frame
        bone_count = 0;
        skinned.clear();
        skinned_casters.clear();
        transparent.erase(std::remove_if(transparent.begin(), transparent.end(),
                                         [](const PartDraw* d) { return d->skin != nullptr; }),
                          transparent.end());
    }

    // If the instance upload fails, draw the sky and grid but no parts.
    // Instance records: the camera's opaque parts, its transparent parts,
    // the shadow casters, then the skinned parts and the skinned casters.
    const Uint32 skinned_first = Uint32(opaque.size() + transparent.size() + casters.size());
    const Uint32 skinned_casters_first = skinned_first + Uint32(skinned.size());
    size_t count = skinned_casters_first + skinned_casters.size();
    auto* dst = count > 0 && ensure_instance_capacity(count)
                    ? static_cast<PartInstance*>(SDL_MapGPUTransferBuffer(device_, instance_upload_, true))
                    : nullptr;
    if (!dst) {
        count = 0;
        opaque.clear();
        transparent.clear();
        casters.clear();
        skinned.clear();
        skinned_casters.clear();
        if (bone_dst) SDL_UnmapGPUTransferBuffer(device_, bone_upload_);
    } else {
        size_t i = 0, bone = 0;
        // A skinned part's record points at the bone moves copied for it.
        auto record = [&](const PartDraw* d) {
            std::array<float, 4> layers{-1, -1, -1, -1};
            if (d->surface) {
                const SurfaceMaps& m = *d->surface;
                layers = {float(surface_textures_.layer(m.color, m.pixelated)),
                          float(surface_textures_.layer(m.normal, m.pixelated)),
                          float(surface_textures_.layer(m.roughness, m.pixelated)),
                          float(surface_textures_.layer(m.metalness, m.pixelated))};
            }
            if (!d->skin) return make_instance(*d, layers);
            const PartInstance p = make_instance(*d, layers, uint32_t(bone));
            std::copy(d->bone_moves.begin(), d->bone_moves.end(), bone_dst + bone);
            bone += d->bone_moves.size();
            return p;
        };
        for (const auto* list : {&opaque, &transparent, &casters, &skinned, &skinned_casters})
            for (const PartDraw* d : *list) dst[i++] = record(d);
        SDL_UnmapGPUTransferBuffer(device_, instance_upload_);
        if (bone_dst) SDL_UnmapGPUTransferBuffer(device_, bone_upload_);
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTransferBufferLocation src{instance_upload_, 0};
        SDL_GPUBufferRegion region{instances_, 0, Uint32(count * sizeof(PartInstance))};
        SDL_UploadToGPUBuffer(copy, &src, &region, true);
        if (bone_count > 0) {
            src = {bone_upload_, 0};
            region = {bones_, 0, Uint32(bone_count * sizeof(BoneMove))};
            SDL_UploadToGPUBuffer(copy, &src, &region, true);
        }
        for (const auto* list : {&opaque, &transparent, &casters, &skinned, &skinned_casters})
            for (const PartDraw* d : *list) {
                if (d->mesh) upload_own_mesh(copy, d->mesh);
                if (d->skin) upload_skin_mesh(copy, d->skin);
            }
        SDL_EndGPUCopyPass(copy);
    }
    surface_textures_.upload(cmd);  // maps the records above named for the first time
    release_unused_meshes();

    // The interfaces' quads, uploaded before the passes begin: the world
    // interfaces' lists, then the screen's, one after another in one
    // buffer. If the upload fails the frame is drawn without them.
    std::vector<const gui::GuiDrawList*> gui_lists;
    if (frame.world_gui)
        for (const gui::WorldGui& w : *frame.world_gui) gui_lists.push_back(&w.list);
    if (frame.gui) gui_lists.push_back(frame.gui);
    size_t gui_count = 0, gradient_count = 0;
    for (const gui::GuiDrawList* l : gui_lists) gui_count += l->quads.size(), gradient_count += l->gradients.size();
    const size_t gui_slots = gui_count + gradient_count * kSlotsPerGradient;
    if (gui_count > 0) {
        auto* gdst = ensure_gui_capacity(gui_slots)
                         ? static_cast<GuiInstance*>(SDL_MapGPUTransferBuffer(device_, gui_upload_, true))
                         : nullptr;
        if (!gdst) {
            gui_count = 0;
        } else {
            auto* gradients = reinterpret_cast<GuiGradientSlots*>(gdst + gui_count);
            size_t first_gradient = gui_count;
            for (const gui::GuiDrawList* l : gui_lists) {
                for (const gui::GuiQuad& q : l->quads) *gdst++ = make_gui_instance(q, first_gradient);
                for (const gui::GuiGradient& g : l->gradients) *gradients++ = make_gui_gradient(g);
                first_gradient += l->gradients.size() * kSlotsPerGradient;
            }
            SDL_UnmapGPUTransferBuffer(device_, gui_upload_);
            SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTransferBufferLocation src{gui_upload_, 0};
            SDL_GPUBufferRegion region{gui_instances_, 0, Uint32(gui_slots * sizeof(GuiInstance))};
            SDL_UploadToGPUBuffer(copy, &src, &region, true);
            // The glyph atlas, when letters were added since the last upload.
            const gui::GlyphAtlas* atlas = frame.gui_atlas;
            if (atlas && atlas->version != glyph_version_) {
                const Uint32 bytes = Uint32(atlas->pixels.size());
                SDL_GPUTransferBufferCreateInfo tb{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
                SDL_GPUTransferBuffer* up = SDL_CreateGPUTransferBuffer(device_, &tb);
                void* p = up ? SDL_MapGPUTransferBuffer(device_, up, false) : nullptr;
                if (p) {
                    std::memcpy(p, atlas->pixels.data(), bytes);
                    SDL_UnmapGPUTransferBuffer(device_, up);
                    SDL_GPUTextureTransferInfo from{up, 0, 0, 0};
                    SDL_GPUTextureRegion to{};
                    to.texture = glyph_atlas_;
                    to.w = to.h = Uint32(gui::GlyphAtlas::kSize);
                    to.d = 1;
                    SDL_UploadToGPUTexture(copy, &from, &to, false);
                    glyph_version_ = atlas->version;
                }
                if (up) SDL_ReleaseGPUTransferBuffer(device_, up);  // freed once the copy is done
            }
            // Images seen for the first time.
            for (const gui::GuiDrawList* l : gui_lists)
            for (size_t i = 0; i < l->quads.size() && frame.gui_images; ++i) {
                const uint32_t id = l->quads[i].image;
                if (!id || gui_images_.count(id)) continue;
                const gui::Image* img = frame.gui_images->get(id);
                SDL_GPUTexture* t = nullptr;
                if (img) {
                    SDL_GPUTextureCreateInfo ti{};
                    ti.type = SDL_GPU_TEXTURETYPE_2D;
                    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
                    ti.width = Uint32(img->width);
                    ti.height = Uint32(img->height);
                    ti.layer_count_or_depth = 1;
                    ti.num_levels = 1;
                    t = SDL_CreateGPUTexture(device_, &ti);
                    const Uint32 bytes = Uint32(img->rgba.size());
                    SDL_GPUTransferBufferCreateInfo tb{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
                    SDL_GPUTransferBuffer* up = t ? SDL_CreateGPUTransferBuffer(device_, &tb) : nullptr;
                    void* p = up ? SDL_MapGPUTransferBuffer(device_, up, false) : nullptr;
                    if (p) {
                        std::memcpy(p, img->rgba.data(), bytes);
                        SDL_UnmapGPUTransferBuffer(device_, up);
                        SDL_GPUTextureTransferInfo from{up, 0, 0, 0};
                        SDL_GPUTextureRegion to{};
                        to.texture = t;
                        to.w = ti.width;
                        to.h = ti.height;
                        to.d = 1;
                        SDL_UploadToGPUTexture(copy, &from, &to, false);
                    } else if (t) {  // out of memory: no texture, tried again next frame
                        SDL_ReleaseGPUTexture(device_, t);
                        t = nullptr;
                    }
                    if (up) SDL_ReleaseGPUTransferBuffer(device_, up);
                }
                if (t) gui_images_[id] = t;
            }
            SDL_EndGPUCopyPass(copy);
        }
    }

    // The particle quads, uploaded the same way. If the upload fails the
    // frame is drawn without particles.
    size_t particle_count = frame.particles ? frame.particles->size() : 0;
    if (particle_count > 0) {
        auto* pdst = ensure_particle_capacity(particle_count)
                         ? static_cast<ParticleQuad*>(SDL_MapGPUTransferBuffer(device_, particle_upload_, true))
                         : nullptr;
        if (!pdst) {
            particle_count = 0;
        } else {
            std::memcpy(pdst, frame.particles->data(), particle_count * sizeof(ParticleQuad));
            SDL_UnmapGPUTransferBuffer(device_, particle_upload_);
            SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
            SDL_GPUTransferBufferLocation src{particle_upload_, 0};
            SDL_GPUBufferRegion region{particle_instances_, 0, Uint32(particle_count * sizeof(ParticleQuad))};
            SDL_UploadToGPUBuffer(copy, &src, &region, true);
            SDL_EndGPUCopyPass(copy);
        }
    }

    SDL_GPUBufferBinding vbufs[2] = {{mesh_vertices_, 0}, {instances_, 0}};
    SDL_GPUBufferBinding ibuf{mesh_indices_, 0};

    // The shadow map, cleared even with nothing to cast, so last frame's
    // shadows never linger.
    {
        SDL_GPUDepthStencilTargetInfo sm{};
        sm.texture = shadow_map_;
        sm.clear_depth = 1.0f;
        sm.load_op = SDL_GPU_LOADOP_CLEAR;
        sm.store_op = SDL_GPU_STOREOP_STORE;
        sm.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        sm.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        SDL_GPURenderPass* shadow_pass = SDL_BeginGPURenderPass(cmd, nullptr, 0, &sm);
        if (!casters.empty()) {
            SDL_BindGPUGraphicsPipeline(shadow_pass, shadow_pipeline_);
            SDL_PushGPUVertexUniformData(cmd, 0, &frame.shadow.view_projection, sizeof(Mat4));
            SDL_BindGPUVertexBuffers(shadow_pass, 0, vbufs, 2);
            SDL_BindGPUIndexBuffer(shadow_pass, &ibuf, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            draw_batched(shadow_pass, casters, Uint32(opaque.size() + transparent.size()));
        }
        if (!skinned_casters.empty()) {
            SDL_BindGPUGraphicsPipeline(shadow_pass, skin_shadow_pipeline_);
            SDL_PushGPUVertexUniformData(cmd, 0, &frame.shadow.view_projection, sizeof(Mat4));
            SDL_BindGPUVertexStorageBuffers(shadow_pass, 0, &bones_, 1);
            draw_skinned(shadow_pass, skinned_casters, skinned_casters_first);
        }
        SDL_EndGPURenderPass(shadow_pass);
    }

    SDL_GPUColorTargetInfo target{};
    target.clear_color = SDL_FColor{0.5f, 0.6f, 0.7f, kSkyDistance};  // the sky covers it anyway
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    if (scene_msaa_) {
        target.texture = scene_msaa_;
        target.resolve_texture = scene_;
        target.store_op = SDL_GPU_STOREOP_RESOLVE;
    } else {
        target.texture = scene_;
        target.store_op = SDL_GPU_STOREOP_STORE;
    }
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_;
    depth.clear_depth = 0.0f;  // reversed depth: 0 is the far plane
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, &depth);

    const SceneLighting& light = frame.lighting;
    const float t = std::tan(cam.fov_y_degrees * kPi / 360.0f);
    const SkyParams sky_look = sky_params(light);
    const SkyUniforms sky{v4(cam.right_vector() * (t * aspect), 0), v4(cam.up_vector() * t, 0),
                          v4(cam.look_vector(), 0), sky_look};
    SDL_BindGPUGraphicsPipeline(pass, sky_pipeline_);
    SDL_PushGPUFragmentUniformData(cmd, 0, &sky, sizeof sky);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);

    // The shadow terms: on/off, the map's texel size and depth range in
    // studs (for the shader's bias), and how far shadows reach.

    const LightUniforms lu{v4(light.sun_direction, light.brightness),
                           v4(light.light_color, 0),
                           v4(light.ambient, 0),
                           v4(light.outdoor_ambient, 0),
                           v4(light.color_shift_top, 0),
                           v4(light.color_shift_bottom, light.shadow_softness),
                           v4(eye, frame.time),
                           frame.shadow.view_projection,
                           {shadows ? 1.0f : 0.0f, frame.shadow.texel, 1 / frame.shadow.depth_range, kShadowDistance},
                           sky_look};
    // part.frag's samplers: the shadow map, then the surface maps' array,
    // smoothed and pixelated.
    const SDL_GPUTextureSamplerBinding part_samplers[3] = {
        {shadow_map_, shadow_sampler_},
        {surface_textures_.array(), surface_textures_.sampler()},
        {surface_textures_.array(), surface_textures_.nearest_sampler()}};
    SDL_PushGPUVertexUniformData(cmd, 0, &view_projection, sizeof view_projection);
    SDL_PushGPUFragmentUniformData(cmd, 0, &lu, sizeof lu);
    if (!opaque.empty()) {
        SDL_BindGPUGraphicsPipeline(pass, part_pipeline_);
        SDL_BindGPUFragmentSamplers(pass, 0, part_samplers, 3);
        SDL_BindGPUVertexBuffers(pass, 0, vbufs, 2);
        SDL_BindGPUIndexBuffer(pass, &ibuf, SDL_GPU_INDEXELEMENTSIZE_32BIT);
        draw_batched(pass, opaque, 0);
    }
    if (!skinned.empty()) {
        SDL_BindGPUGraphicsPipeline(pass, skin_pipeline_);
        SDL_BindGPUFragmentSamplers(pass, 0, part_samplers, 3);
        SDL_BindGPUVertexStorageBuffers(pass, 0, &bones_, 1);
        draw_skinned(pass, skinned, skinned_first);
    }

    if (frame.show_grid) {
        const GridPlane& g = frame.grid;
        const GridUniforms gu{view_projection, {g.min_x, g.max_x, g.min_z, g.max_z}, {g.y + kGridLift, 0, 0, 0}};
        const Vec4 camera = v4(eye, 0);
        SDL_BindGPUGraphicsPipeline(pass, grid_pipeline_);
        SDL_PushGPUVertexUniformData(cmd, 0, &gu, sizeof gu);
        SDL_PushGPUFragmentUniformData(cmd, 0, &camera, sizeof camera);
        SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);
    }

    if (!transparent.empty()) {
        // Back to front, so plain and skinned parts take turns: switch
        // pipelines only when the kind changes, and rebind what the new
        // pipeline reads each time. light_color.w tells part.frag these are
        // see-through, so it writes coverage rather than distance in alpha.
        LightUniforms see_through = lu;
        see_through.light_color.w = 1;
        SDL_PushGPUVertexUniformData(cmd, 0, &view_projection, sizeof view_projection);
        SDL_PushGPUFragmentUniformData(cmd, 0, &see_through, sizeof see_through);
        int bound = -1;  // 0: plain blend pipeline, 1: skinned
        for (size_t i = 0; i < transparent.size(); ++i) {
            const PartDraw& d = *transparent[i];
            const Uint32 instance = Uint32(opaque.size() + i);
            const int kind = d.skin ? 1 : 0;
            if (kind != bound) {
                SDL_BindGPUGraphicsPipeline(pass, kind ? skin_blend_pipeline_ : part_blend_pipeline_);
                SDL_BindGPUFragmentSamplers(pass, 0, part_samplers, 3);
                if (kind) SDL_BindGPUVertexStorageBuffers(pass, 0, &bones_, 1);
                bound = kind;
            }
            if (d.skin) {
                draw_skin_mesh(pass, d, instance, 1);
                continue;
            }
            if (d.mesh) {
                draw_own_mesh(pass, d, instance, 1);
                continue;
            }
            // draw_own_mesh and draw_skin_mesh bind their own buffers, so
            // bind the shape meshes again before each shape.
            SDL_BindGPUVertexBuffers(pass, 0, vbufs, 2);
            SDL_BindGPUIndexBuffer(pass, &ibuf, SDL_GPU_INDEXELEMENTSIZE_32BIT);
            const ShapeRange& s = shapes_[int(d.shape)];
            SDL_DrawGPUIndexedPrimitives(pass, s.index_count, 1, s.first_index, s.vertex_offset, instance);
        }
    }
    // Particles after the transparent parts, already sorted among
    // themselves (design note 0020 says why not with the parts).
    if (particle_count > 0) {
        SDL_BindGPUGraphicsPipeline(pass, particle_pipeline_);
        SDL_PushGPUVertexUniformData(cmd, 0, &view_projection, sizeof view_projection);
        SDL_GPUBufferBinding pb{particle_instances_, 0};
        SDL_BindGPUVertexBuffers(pass, 0, &pb, 1);
        SDL_DrawGPUPrimitives(pass, 6, Uint32(particle_count), 0, 0);
    }
    // The interfaces, each in its own order (engine/gui already sorted
    // them back to front): world interfaces far first, into the scene
    // image; then, after the post effects, the screen interface over
    // everything. Their quads sit in the instance buffer in that order.
    const float scale = frame.gui_scale > 0 ? frame.gui_scale : 1;
    const float gui_w = float(width) / scale, gui_h = float(height) / scale;
    SDL_GPUBufferBinding gb{gui_instances_, 0};
    size_t base = 0;  // the list's first quad in the instance buffer
    // One draw per run of quads that read the same texture: the glyph
    // atlas for fills and letters, or one image. Runs keep list order.
    // `linear` turns gui.frag's sRGB colours linear for the scene image.
    auto draw_list = [&](SDL_GPURenderPass* into, const gui::GuiDrawList& list, const Mat4& to_clip,
                         SDL_GPUGraphicsPipeline* pipeline, bool linear) {
        const size_t n = list.quads.size();
        if (n == 0) return;
        SDL_BindGPUGraphicsPipeline(into, pipeline);
        SDL_PushGPUVertexUniformData(cmd, 0, &to_clip, sizeof to_clip);
        const Vec4 output{linear ? 1.0f : 0.0f, 0, 0, 0};
        SDL_PushGPUFragmentUniformData(cmd, 0, &output, sizeof output);
        SDL_BindGPUVertexBuffers(into, 0, &gb, 1);
        SDL_BindGPUFragmentStorageBuffers(into, 0, &gui_instances_, 1);
        auto texture_of = [&](size_t i) {
            const uint32_t id = list.quads[i].image;
            if (!id) return glyph_atlas_;
            auto it = gui_images_.find(id);
            return it == gui_images_.end() ? static_cast<SDL_GPUTexture*>(nullptr) : it->second;
        };
        for (size_t first = 0; first < n;) {
            SDL_GPUTexture* t = texture_of(first);
            size_t last = first + 1;
            while (last < n && texture_of(last) == t) ++last;
            if (t) {  // an image that failed to upload is skipped
                const SDL_GPUTextureSamplerBinding b{t, glyph_sampler_};
                SDL_BindGPUFragmentSamplers(into, 0, &b, 1);
                SDL_DrawGPUPrimitives(into, 6, Uint32(last - first), 0, Uint32(base + first));
            }
            first = last;
        }
        base += n;
    };
    if (gui_count > 0 && frame.world_gui)
        for (const gui::WorldGui& w : *frame.world_gui) {
            Mat4 to_clip;
            if (world_gui_to_clip(w, view_projection, gui_w, gui_h, &to_clip))
                draw_list(pass, w.list, to_clip, w.always_on_top ? world_gui_pipeline_ : gui_depth_pipeline_, true);
            else
                base += w.list.quads.size();  // behind the camera: skipped
        }
    SDL_EndGPURenderPass(pass);

    // Post effects, from the scene image into the picture the editor shows.
    PostFrame post;
    post.effects = frame.post;
    if (frame.post.sun_rays && light.day > 0) {
        // The sun's place on screen, from a point far along its direction.
        const Vec3 far_sun = eye + light.sun * 1000.0f;
        const Vec4 clip = clip_point(view_projection, far_sun);
        if (clip.w > 0) {
            post.sun_u = clip.x / clip.w * 0.5f + 0.5f;
            post.sun_v = 0.5f - clip.y / clip.w * 0.5f;
            // Fade the rays out as the sun leaves the screen and as it sets.
            const float off = std::max(std::abs(post.sun_u - 0.5f), std::abs(post.sun_v - 0.5f)) - 0.5f;
            post.sun_weight = std::clamp(1 - off * 2, 0.0f, 1.0f) * light.day;
            post.sun_color = light.light_color;
        }
    }
    post_.run(cmd, scene_, color_, post);

    if (gui_count > 0 && frame.gui && !frame.gui->quads.empty()) {
        SDL_GPUColorTargetInfo over{};
        over.texture = color_;
        over.load_op = SDL_GPU_LOADOP_LOAD;
        over.store_op = SDL_GPU_STOREOP_STORE;
        SDL_GPURenderPass* gui_pass = SDL_BeginGPURenderPass(cmd, &over, 1, nullptr);
        draw_list(gui_pass, *frame.gui, screen_to_clip(gui_w, gui_h), gui_pipeline_, false);
        SDL_EndGPURenderPass(gui_pass);
    }
    return color_;
}

}  // namespace goblocks::render
