// The post-effect passes. See post_effects.hpp.
#include "post_effects.hpp"

#include <algorithm>
#include <cmath>

#include "shaders/composite.frag.h"
#include "shaders/post_down.frag.h"
#include "shaders/post_up.frag.h"
#include "shaders/sun_rays.frag.h"

namespace goblocks::render {

namespace {

struct Vec4 {
    float x, y, z, w;
};

// Uniform blocks, std140 vec4s, matching the shaders' blocks of the same name.
struct DownUniforms {
    Vec4 texel, params;
};
struct UpUniforms {
    Vec4 texel;
};
struct RaysUniforms {
    Vec4 sun, color;
};
struct CompositeUniforms {
    Vec4 bloom, blur, focus, rays, correction, tint;
};

SDL_GPUShader* fragment_shader(SDL_GPUDevice* device, const uint32_t* code, size_t size, Uint32 samplers) {
    SDL_GPUShaderCreateInfo info{};
    info.code = reinterpret_cast<const unsigned char*>(code);
    info.code_size = size;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_SPIRV;
    info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    info.num_uniform_buffers = 1;
    info.num_samplers = samplers;
    return SDL_CreateGPUShader(device, &info);
}

int level_width(int width, int level) { return std::max(1, width >> (level + 1)); }

}  // namespace

int post_levels(float size) {
    const float s = std::max(size, 2.0f);
    return std::clamp(int(std::lround(std::log2(s))) - 1, 1, PostEffectPasses::kMaxLevels);
}

bool PostEffectPasses::init(SDL_GPUDevice* device, SDL_GPUShader* fullscreen_vs, SDL_GPUTextureFormat output_format,
                            std::string* error) {
    device_ = device;
    SDL_GPUShader* down_fs = fragment_shader(device, kPost_downFrag, sizeof kPost_downFrag, 1);
    SDL_GPUShader* up_fs = fragment_shader(device, kPost_upFrag, sizeof kPost_upFrag, 1);
    SDL_GPUShader* rays_fs = fragment_shader(device, kSun_raysFrag, sizeof kSun_raysFrag, 1);
    SDL_GPUShader* composite_fs = fragment_shader(device, kCompositeFrag, sizeof kCompositeFrag, 4);

    SDL_GPUColorTargetDescription chain_target{};
    chain_target.format = kSceneFormat;
    SDL_GPUColorTargetDescription add_target = chain_target;
    add_target.blend_state.enable_blend = true;
    add_target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    add_target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    add_target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    add_target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    add_target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
    add_target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    SDL_GPUColorTargetDescription output_target{};
    output_target.format = output_format;

    auto make = [&](SDL_GPUShader* fs, const SDL_GPUColorTargetDescription* target) -> SDL_GPUGraphicsPipeline* {
        if (!fs || !fullscreen_vs) return nullptr;
        SDL_GPUGraphicsPipelineCreateInfo p{};
        p.vertex_shader = fullscreen_vs;
        p.fragment_shader = fs;
        p.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
        p.target_info.color_target_descriptions = target;
        p.target_info.num_color_targets = 1;
        p.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
        p.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
        return SDL_CreateGPUGraphicsPipeline(device, &p);
    };
    down_ = make(down_fs, &chain_target);
    up_add_ = make(up_fs, &add_target);
    up_ = make(up_fs, &chain_target);
    rays_ = make(rays_fs, &chain_target);
    composite_ = make(composite_fs, &output_target);
    for (SDL_GPUShader* s : {down_fs, up_fs, rays_fs, composite_fs})
        if (s) SDL_ReleaseGPUShader(device, s);

    SDL_GPUSamplerCreateInfo si{};
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    sampler_ = SDL_CreateGPUSampler(device, &si);

    if (!down_ || !up_add_ || !up_ || !rays_ || !composite_ || !sampler_) {
        if (error) *error = std::string("could not create the post-effect passes: ") + SDL_GetError();
        release();
        return false;
    }
    return true;
}

void PostEffectPasses::release() {
    if (!device_) return;
    for (SDL_GPUGraphicsPipeline** p : {&down_, &up_add_, &up_, &rays_, &composite_})
        if (*p) SDL_ReleaseGPUGraphicsPipeline(device_, *p), *p = nullptr;
    if (sampler_) SDL_ReleaseGPUSampler(device_, sampler_), sampler_ = nullptr;
    for (int i = 0; i < kMaxLevels; ++i)
        for (SDL_GPUTexture** t : {&bloom_[i], &blur_[i]})
            if (*t) SDL_ReleaseGPUTexture(device_, *t), *t = nullptr;
    if (sun_rays_) SDL_ReleaseGPUTexture(device_, sun_rays_), sun_rays_ = nullptr;
    width_ = height_ = 0;
    device_ = nullptr;
}

bool PostEffectPasses::ensure_size(int width, int height) {
    if (bloom_[0] && width == width_ && height == height_) return true;
    for (int i = 0; i < kMaxLevels; ++i)
        for (SDL_GPUTexture** t : {&bloom_[i], &blur_[i]})
            if (*t) SDL_ReleaseGPUTexture(device_, *t), *t = nullptr;
    if (sun_rays_) SDL_ReleaseGPUTexture(device_, sun_rays_), sun_rays_ = nullptr;
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = kSceneFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    bool ok = true;
    for (int i = 0; i < kMaxLevels; ++i) {
        info.width = Uint32(level_width(width, i));
        info.height = Uint32(level_width(height, i));
        bloom_[i] = SDL_CreateGPUTexture(device_, &info);
        blur_[i] = SDL_CreateGPUTexture(device_, &info);
        ok = ok && bloom_[i] && blur_[i];
    }
    info.width = Uint32(level_width(width, 0));
    info.height = Uint32(level_width(height, 0));
    sun_rays_ = SDL_CreateGPUTexture(device_, &info);
    width_ = width;
    height_ = height;
    if (!ok || !sun_rays_) {
        width_ = height_ = 0;  // try again next frame
        return false;
    }
    return true;
}

void PostEffectPasses::draw(SDL_GPUCommandBuffer* cmd, SDL_GPUGraphicsPipeline* pipeline, SDL_GPUTexture* target,
                            bool keep, SDL_GPUTexture* const* sources, int source_count, const void* uniforms,
                            Uint32 uniform_bytes) {
    SDL_GPUColorTargetInfo t{};
    t.texture = target;
    t.load_op = keep ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_DONT_CARE;
    t.store_op = SDL_GPU_STOREOP_STORE;
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(cmd, &t, 1, nullptr);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    SDL_GPUTextureSamplerBinding b[4]{};
    for (int i = 0; i < source_count; ++i) b[i] = {sources[i], sampler_};
    SDL_BindGPUFragmentSamplers(pass, 0, b, Uint32(source_count));
    SDL_PushGPUFragmentUniformData(cmd, 0, uniforms, uniform_bytes);
    SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
    SDL_EndGPURenderPass(pass);
}

// Halves `from` (the scene when from_level is -1, else level from_level of
// a chain) into `to`.
void PostEffectPasses::down(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* from, int from_level, SDL_GPUTexture* to,
                            float threshold) {
    const float w = from_level < 0 ? float(width_) : float(level_width(width_, from_level));
    const float h = from_level < 0 ? float(height_) : float(level_width(height_, from_level));
    const DownUniforms u{{1 / w, 1 / h, 0, 0}, {threshold, 0, 0, 0}};
    draw(cmd, down_, to, false, &from, 1, &u, sizeof u);
}

// Smooths chain level `level + 1` up into `level`, adding (bloom) or
// replacing (blur).
void PostEffectPasses::up(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* chain[], int level, bool add) {
    const UpUniforms u{{1 / float(level_width(width_, level + 1)), 1 / float(level_width(height_, level + 1)), 0, 0}};
    draw(cmd, add ? up_add_ : up_, chain[level], add, &chain[level + 1], 1, &u, sizeof u);
}

void PostEffectPasses::run(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* scene, SDL_GPUTexture* output,
                           const PostFrame& frame) {
    const PostEffects& e = frame.effects;

    // Bloom: the pixels above Threshold, spread over `levels` halvings.
    const int bloom_levels = e.bloom ? post_levels(e.bloom_size) : 0;
    if (bloom_levels > 0) {
        down(cmd, scene, -1, bloom_[0], e.bloom_threshold);
        for (int i = 1; i < bloom_levels; ++i) down(cmd, bloom_[i - 1], i - 1, bloom_[i], -1);
        for (int i = bloom_levels - 2; i >= 0; --i) up(cmd, bloom_, i, true);
    }

    // Blur and depth of field share one blurred copy of the scene. Depth of
    // field uses three halvings (eight pixels) unless Blur asks for more.
    int blur_levels = e.blur ? post_levels(e.blur_size) : 0;
    if (e.depth_of_field) blur_levels = std::max(blur_levels, 3);
    if (blur_levels > 0) {
        down(cmd, scene, -1, blur_[0], -1);
        for (int i = 1; i < blur_levels; ++i) down(cmd, blur_[i - 1], i - 1, blur_[i], -1);
        for (int i = blur_levels - 2; i >= 0; --i) up(cmd, blur_, i, false);
    }

    const bool rays = e.sun_rays && frame.sun_weight > 0;
    if (rays) {
        const Vec4 c{frame.sun_color.x, frame.sun_color.y, frame.sun_color.z, 0};
        const RaysUniforms u{{frame.sun_u, frame.sun_v, e.sun_rays_intensity * frame.sun_weight, e.sun_rays_spread},
                             c};
        draw(cmd, rays_, sun_rays_, false, &scene, 1, &u, sizeof u);
    }

    // Each bloom level holds its share once the chain has added them up, so
    // the sum is divided by the levels; 2 is tuned by eye so the default
    // Intensity gives Neon a clear but soft glow.
    const CompositeUniforms u{
        {bloom_levels > 0 ? 1.0f : 0.0f, bloom_levels > 0 ? e.bloom_intensity * 2 / float(bloom_levels) : 0, 0, 0},
        {e.blur ? 1.0f : e.depth_of_field ? 2.0f : 0.0f, 0, 0, 0},
        {e.focus_distance, e.in_focus_radius, e.near_intensity, e.far_intensity},
        {rays ? 1.0f : 0.0f, 0, 0, 0},
        {e.color_correction ? 1.0f : 0.0f, e.brightness, e.contrast, e.saturation},
        {e.tint.x, e.tint.y, e.tint.z, 0}};
    SDL_GPUTexture* const sources[4] = {scene, bloom_[0], blur_[0], sun_rays_};
    draw(cmd, composite_, output, false, sources, 4, &u, sizeof u);
}

}  // namespace goblocks::render
