// GPU side of the 3D view. See renderer.hpp for the overview.
#include "renderer.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "materials.hpp"

// SPIR-V compiled from shaders/*.vert and *.frag at build time (see
// engine/render/CMakeLists.txt); each header defines one uint32_t array.
#include "shaders/grid.frag.h"
#include "shaders/grid.vert.h"
#include "shaders/part.frag.h"
#include "shaders/part.vert.h"
#include "shaders/sky.frag.h"
#include "shaders/sky.vert.h"

namespace goblocks::render {

namespace {

// One per part, read by part.vert as per-instance vertex attributes.
struct PartInstance {
    float row0[4], row1[4], row2[4];  // rotation rows, position in w
    float size[4];                    // render size, w = top mark
    float color[4];                   // sRGB, a = opacity
    float material[4];                // pattern, scale, contrast, roughness
    float extra[4];                   // specular, emissive, reflectance, unused
};
static_assert(sizeof(PartInstance) == 7 * 16, "part.vert expects seven vec4 attributes");

PartInstance make_instance(const PartDraw& d) {
    const MaterialLook& m = material_look(d.material);
    const auto& r = d.rotation;
    PartInstance p{};
    const float rows[3][4] = {{r[0], r[1], r[2], d.position.x},
                              {r[3], r[4], r[5], d.position.y},
                              {r[6], r[7], r[8], d.position.z}};
    std::memcpy(p.row0, rows[0], sizeof p.row0);
    std::memcpy(p.row1, rows[1], sizeof p.row1);
    std::memcpy(p.row2, rows[2], sizeof p.row2);
    const float size[4] = {d.size.x, d.size.y, d.size.z, float(d.mark)};
    std::memcpy(p.size, size, sizeof size);
    const float color[4] = {d.color.x, d.color.y, d.color.z, std::min(1.0f - d.transparency, m.min_alpha)};
    std::memcpy(p.color, color, sizeof color);
    const float mat[4] = {float(m.pattern), m.scale, m.contrast, m.roughness};
    std::memcpy(p.material, mat, sizeof mat);
    const float extra[4] = {m.specular, m.emissive, d.reflectance, 0};
    std::memcpy(p.extra, extra, sizeof extra);
    return p;
}

struct Vec4 {
    float x, y, z, w;
};

// Uniform blocks, laid out as std140 in the shaders (vec4s and a mat4 only,
// so there is no padding to get wrong).
struct SkyUniforms {
    Vec4 right, up, look, sun;
};
struct LightUniforms {
    Vec4 sun, ambient, outdoor_ambient, camera;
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

}  // namespace

SDL_GPUShader* Renderer::shader(const unsigned char* code, size_t size, SDL_GPUShaderStage stage,
                                Uint32 uniform_buffers, std::string* error) {
    SDL_GPUShaderCreateInfo info{};
    info.code = code;
    info.code_size = size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = stage;
    info.num_uniform_buffers = uniform_buffers;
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

    // Depth and multisampling: take the best the GPU offers.
    depth_format_ = SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                                 SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
                        ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                        : SDL_GPU_TEXTUREFORMAT_D24_UNORM;
    samples_ = SDL_GPUTextureSupportsSampleCount(device, kColorFormat, SDL_GPU_SAMPLECOUNT_4) &&
                       SDL_GPUTextureSupportsSampleCount(device, depth_format_, SDL_GPU_SAMPLECOUNT_4)
                   ? SDL_GPU_SAMPLECOUNT_4
                   : SDL_GPU_SAMPLECOUNT_1;

    auto bytes = [](const uint32_t* words) { return reinterpret_cast<const unsigned char*>(words); };
    SDL_GPUShader* sky_vs = shader(bytes(kSkyVert), sizeof kSkyVert, SDL_GPU_SHADERSTAGE_VERTEX, 0, error);
    SDL_GPUShader* sky_fs = shader(bytes(kSkyFrag), sizeof kSkyFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, error);
    SDL_GPUShader* part_vs = shader(bytes(kPartVert), sizeof kPartVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, error);
    SDL_GPUShader* part_fs = shader(bytes(kPartFrag), sizeof kPartFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, error);
    SDL_GPUShader* grid_vs = shader(bytes(kGridVert), sizeof kGridVert, SDL_GPU_SHADERSTAGE_VERTEX, 1, error);
    SDL_GPUShader* grid_fs = shader(bytes(kGridFrag), sizeof kGridFrag, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, error);
    const bool shaders_ok = sky_vs && sky_fs && part_vs && part_fs && grid_vs && grid_fs;

    SDL_GPUColorTargetDescription opaque_target{};
    opaque_target.format = kColorFormat;
    SDL_GPUColorTargetDescription blend_target = opaque_target;
    blend_target.blend_state.enable_blend = true;
    blend_target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    blend_target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend_target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    blend_target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    blend_target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    blend_target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;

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
        SDL_GPUVertexAttribute attrs[9]{};
        attrs[0] = {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0};
        attrs[1] = {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, sizeof(Vec3)};
        for (Uint32 i = 0; i < 7; ++i) attrs[2 + i] = {2 + i, 1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, i * 16};
        SDL_GPUGraphicsPipelineCreateInfo part = base_info(part_vs, part_fs, &opaque_target);
        part.vertex_input_state.vertex_buffer_descriptions = buffers;
        part.vertex_input_state.num_vertex_buffers = 2;
        part.vertex_input_state.vertex_attributes = attrs;
        part.vertex_input_state.num_vertex_attributes = 9;
        part.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_BACK;
        part.depth_stencil_state.enable_depth_test = true;
        part.depth_stencil_state.enable_depth_write = true;
        part.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS;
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
        grid.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
        grid_pipeline_ = SDL_CreateGPUGraphicsPipeline(device, &grid);
    }
    for (SDL_GPUShader* s : {sky_vs, sky_fs, part_vs, part_fs, grid_vs, grid_fs})
        if (s) SDL_ReleaseGPUShader(device, s);
    if (!sky_pipeline_ || !part_pipeline_ || !part_blend_pipeline_ || !grid_pipeline_) {
        if (error && error->empty()) *error = std::string("could not create the 3D pipelines: ") + SDL_GetError();
        release();
        return false;
    }

    // All five shape meshes share one vertex and one index buffer.
    std::vector<MeshVertex> vertices;
    std::vector<uint16_t> indices;
    for (int s = 0; s < kPartShapeCount; ++s) {
        const Mesh m = build_part_mesh(PartShape(s));
        shapes_[s] = {Uint32(indices.size()), Uint32(m.indices.size()), Sint32(vertices.size())};
        vertices.insert(vertices.end(), m.vertices.begin(), m.vertices.end());
        indices.insert(indices.end(), m.indices.begin(), m.indices.end());
    }
    const Uint32 vbytes = Uint32(vertices.size() * sizeof(MeshVertex)), ibytes = Uint32(indices.size() * 2);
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

void Renderer::release() {
    if (!device_) return;
    for (SDL_GPUGraphicsPipeline** p : {&sky_pipeline_, &part_pipeline_, &part_blend_pipeline_, &grid_pipeline_})
        if (*p) SDL_ReleaseGPUGraphicsPipeline(device_, *p), *p = nullptr;
    for (SDL_GPUBuffer** b : {&mesh_vertices_, &mesh_indices_, &instances_})
        if (*b) SDL_ReleaseGPUBuffer(device_, *b), *b = nullptr;
    if (instance_upload_) SDL_ReleaseGPUTransferBuffer(device_, instance_upload_), instance_upload_ = nullptr;
    for (SDL_GPUTexture** t : {&color_, &color_msaa_, &depth_})
        if (*t) SDL_ReleaseGPUTexture(device_, *t), *t = nullptr;
    instance_capacity_ = 0;
    width_ = height_ = 0;
    device_ = nullptr;
}

bool Renderer::ensure_targets(int width, int height) {
    if (color_ && width == width_ && height == height_) return true;
    for (SDL_GPUTexture** t : {&color_, &color_msaa_, &depth_})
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
    if (samples_ != SDL_GPU_SAMPLECOUNT_1) {
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        info.sample_count = samples_;
        color_msaa_ = SDL_CreateGPUTexture(device_, &info);
    }
    info.format = depth_format_;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    info.sample_count = samples_;
    depth_ = SDL_CreateGPUTexture(device_, &info);
    if (!color_ || !depth_ || (samples_ != SDL_GPU_SAMPLECOUNT_1 && !color_msaa_)) {
        // Out of memory or a lost device: drop everything and try again next
        // frame, so the view goes blank instead of drawing with a null target.
        for (SDL_GPUTexture** t : {&color_, &color_msaa_, &depth_})
            if (*t) SDL_ReleaseGPUTexture(device_, *t), *t = nullptr;
        width_ = height_ = 0;
        return false;
    }
    width_ = width;
    height_ = height;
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
    std::vector<const PartDraw*> opaque, transparent;
    for (const PartDraw& d : frame.parts->opaque) opaque.push_back(&d);
    std::stable_sort(opaque.begin(), opaque.end(),
                     [](const PartDraw* a, const PartDraw* b) { return int(a->shape) < int(b->shape); });
    for (const PartDraw& d : frame.parts->transparent) transparent.push_back(&d);
    const Vec3 eye = cam.position();
    std::sort(transparent.begin(), transparent.end(), [&](const PartDraw* a, const PartDraw* b) {
        return length(a->position - eye) > length(b->position - eye);
    });

    // If the instance upload fails, draw the sky and grid but no parts.
    size_t count = opaque.size() + transparent.size();
    auto* dst = count > 0 && ensure_instance_capacity(count)
                    ? static_cast<PartInstance*>(SDL_MapGPUTransferBuffer(device_, instance_upload_, true))
                    : nullptr;
    if (!dst) {
        count = 0;
        opaque.clear();
        transparent.clear();
    } else {
        size_t i = 0;
        for (const PartDraw* d : opaque) dst[i++] = make_instance(*d);
        for (const PartDraw* d : transparent) dst[i++] = make_instance(*d);
        SDL_UnmapGPUTransferBuffer(device_, instance_upload_);
        SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTransferBufferLocation src{instance_upload_, 0};
        SDL_GPUBufferRegion region{instances_, 0, Uint32(count * sizeof(PartInstance))};
        SDL_UploadToGPUBuffer(copy, &src, &region, true);
        SDL_EndGPUCopyPass(copy);
    }

    SDL_GPUColorTargetInfo target{};
    target.clear_color = SDL_FColor{0.5f, 0.6f, 0.7f, 1.0f};
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    if (color_msaa_) {
        target.texture = color_msaa_;
        target.resolve_texture = color_;
        target.store_op = SDL_GPU_STOREOP_RESOLVE;
    } else {
        target.texture = color_;
        target.store_op = SDL_GPU_STOREOP_STORE;
    }
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_;
    depth.clear_depth = 1.0f;
    depth.load_op = SDL_GPU_LOADOP_CLEAR;
    depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
    depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
    depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &target, 1, &depth);

    const SceneLighting& light = frame.lighting;
    const float t = std::tan(cam.fov_y_degrees * kPi / 360.0f);
    const SkyUniforms sky{v4(cam.right_vector() * (t * aspect), 0), v4(cam.up_vector() * t, 0),
                          v4(cam.look_vector(), 0), v4(light.sun_direction, 0)};
    SDL_BindGPUGraphicsPipeline(pass, sky_pipeline_);
    SDL_PushGPUFragmentUniformData(cmd, 0, &sky, sizeof sky);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);

    const LightUniforms lu{v4(light.sun_direction, light.brightness), v4(light.ambient, 0),
                           v4(light.outdoor_ambient, 0), v4(eye, frame.time)};
    SDL_PushGPUVertexUniformData(cmd, 0, &view_projection, sizeof view_projection);
    SDL_PushGPUFragmentUniformData(cmd, 0, &lu, sizeof lu);
    SDL_GPUBufferBinding vbufs[2] = {{mesh_vertices_, 0}, {instances_, 0}};
    SDL_GPUBufferBinding ibuf{mesh_indices_, 0};
    if (count > 0) {
        SDL_BindGPUGraphicsPipeline(pass, part_pipeline_);
        SDL_BindGPUVertexBuffers(pass, 0, vbufs, 2);
        SDL_BindGPUIndexBuffer(pass, &ibuf, SDL_GPU_INDEXELEMENTSIZE_16BIT);
        size_t first = 0;
        while (first < opaque.size()) {
            size_t last = first;
            while (last < opaque.size() && opaque[last]->shape == opaque[first]->shape) ++last;
            const ShapeRange& s = shapes_[int(opaque[first]->shape)];
            SDL_DrawGPUIndexedPrimitives(pass, s.index_count, Uint32(last - first), s.first_index, s.vertex_offset,
                                         Uint32(first));
            first = last;
        }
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
        SDL_BindGPUGraphicsPipeline(pass, part_blend_pipeline_);
        SDL_PushGPUVertexUniformData(cmd, 0, &view_projection, sizeof view_projection);
        SDL_PushGPUFragmentUniformData(cmd, 0, &lu, sizeof lu);
        SDL_BindGPUVertexBuffers(pass, 0, vbufs, 2);
        SDL_BindGPUIndexBuffer(pass, &ibuf, SDL_GPU_INDEXELEMENTSIZE_16BIT);
        for (size_t i = 0; i < transparent.size(); ++i) {
            const ShapeRange& s = shapes_[int(transparent[i]->shape)];
            SDL_DrawGPUIndexedPrimitives(pass, s.index_count, 1, s.first_index, s.vertex_offset,
                                         Uint32(opaque.size() + i));
        }
    }
    SDL_EndGPURenderPass(pass);
    return color_;
}

}  // namespace goblocks::render
