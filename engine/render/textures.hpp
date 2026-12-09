// The image maps parts are drawn with (MaterialVariant, design note 0035),
// kept in one texture array so textured parts still draw in instanced
// batches: each part's instance record carries the layer numbers of its
// maps, and every draw binds the same array.
//
// Public only because renderer.hpp holds one; nothing else uses it.
#pragma once

#include <SDL3/SDL_gpu.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "engine/gui/images.hpp"

namespace goblocks::render {

class SurfaceTextures {
public:
    // Every layer is this many texels square; images of other sizes are
    // resized when loaded.
    static constexpr int kLayerSize = 512;
    // shortcut: a place with more distinct maps than this draws the extra
    // ones untextured; raise it, or pack smaller layers, if places need more.
    static constexpr int kMaxLayers = 128;

    bool init(SDL_GPUDevice* device);
    void release();

    // The layer holding the image `content` names, loading it the first
    // time; -1 for "" or an image that cannot be read. A new layer's
    // pixels reach the GPU at the next upload(). Pixelated maps are resized
    // to the nearest texel rather than smoothly, so they get layers of
    // their own.
    int layer(const std::string& content, bool pixelated = false);

    // Sends the layers added since the last call, growing the array when
    // it is full, and rebuilds the mipmaps. Call outside any pass, before
    // the frame's draws.
    void upload(SDL_GPUCommandBuffer* cmd);

    SDL_GPUTexture* array() const { return array_; }
    SDL_GPUSampler* sampler() const { return sampler_; }
    SDL_GPUSampler* nearest_sampler() const { return nearest_; }

private:
    SDL_GPUTexture* make_array(int layers);

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUTexture* array_ = nullptr;
    SDL_GPUSampler* sampler_ = nullptr;  // trilinear, repeating
    SDL_GPUSampler* nearest_ = nullptr;  // nearest texel, repeating (ResampleMode Pixelated)
    int capacity_ = 0;                   // layers array_ holds
    std::unordered_map<std::string, int> layers_;  // content (+ "#nearest") -> layer, -1 for a failure
    int used_ = 0;                                 // layers handed out
    struct Pending {
        int layer;
        std::vector<uint8_t> rgba;  // kLayerSize square
    };
    std::vector<Pending> pending_;
};

}  // namespace goblocks::render
