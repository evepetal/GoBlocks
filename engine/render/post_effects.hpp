// The post-effect passes that turn the scene's floating-point image into
// the 8-bit picture the editor shows: bloom, blur, depth of field, sun rays
// and colour correction (design note 0034). Only renderer.cpp uses it (it is
// public only because renderer.hpp holds one), and like renderer.cpp it
// talks to SDL's GPU API.
//
// Every pass draws one full-screen triangle (sky.vert) into a texture and
// reads the previous ones. Bloom and blur each keep a chain of images,
// each half the size of the one before: going down the chain spreads the
// light, coming back up smooths it.
#pragma once

#include <SDL3/SDL_gpu.h>

#include <string>

#include "render_math.hpp"
#include "scene.hpp"

namespace goblocks::render {

// What the passes need for one frame besides the effects themselves.
struct PostFrame {
    PostEffects effects;
    // Where the sun is on screen (0..1 from the top left; may be off screen)
    // and how much its rays count (0 when it is behind the camera or set).
    float sun_u = 0, sun_v = 0, sun_weight = 0;
    Vec3 sun_color{1, 1, 1};
};

class PostEffectPasses {
public:
    // The scene image's format: linear colour, with each pixel's distance
    // from the camera in alpha.
    static constexpr SDL_GPUTextureFormat kSceneFormat = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
    // The most halvings a chain makes.
    static constexpr int kMaxLevels = 6;

    PostEffectPasses() = default;
    PostEffectPasses(const PostEffectPasses&) = delete;
    PostEffectPasses& operator=(const PostEffectPasses&) = delete;
    ~PostEffectPasses() { release(); }

    // `fullscreen_vs` is sky.vert, shared with the sky; this keeps no
    // reference to it. `output_format` is the final picture's format.
    bool init(SDL_GPUDevice* device, SDL_GPUShader* fullscreen_vs, SDL_GPUTextureFormat output_format,
              std::string* error);
    void release();

    // Makes the chains fit a view of this size.
    bool ensure_size(int width, int height);

    // Records every pass: reads `scene`, writes `output` (cleared).
    void run(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* scene, SDL_GPUTexture* output, const PostFrame& frame);

private:
    void draw(SDL_GPUCommandBuffer* cmd, SDL_GPUGraphicsPipeline* pipeline, SDL_GPUTexture* target, bool keep,
              SDL_GPUTexture* const* sources, int source_count, const void* uniforms, Uint32 uniform_bytes);
    void down(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* from, int from_level, SDL_GPUTexture* to, float threshold);
    void up(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* chain[], int level, bool add);

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* down_ = nullptr;     // post_down.frag
    SDL_GPUGraphicsPipeline* up_add_ = nullptr;   // post_up.frag, added onto the target (bloom)
    SDL_GPUGraphicsPipeline* up_ = nullptr;       // post_up.frag, replacing the target (blur)
    SDL_GPUGraphicsPipeline* rays_ = nullptr;     // sun_rays.frag
    SDL_GPUGraphicsPipeline* composite_ = nullptr;  // composite.frag, into the output format
    SDL_GPUSampler* sampler_ = nullptr;           // linear, clamped to the edge

    // bloom_[i] and blur_[i] are the view's size halved i + 1 times.
    SDL_GPUTexture* bloom_[kMaxLevels] = {};
    SDL_GPUTexture* blur_[kMaxLevels] = {};
    SDL_GPUTexture* sun_rays_ = nullptr;  // half size
    int width_ = 0, height_ = 0;
};

// How many halvings bloom and blur use for an effect's Size: about one per
// doubling of Size, at least one. Plain maths, tested without a GPU.
int post_levels(float size);

}  // namespace goblocks::render
