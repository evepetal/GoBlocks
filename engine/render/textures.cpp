#include "textures.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace goblocks::render {

namespace {

// Bilinear resize of an RGBA image to size x size, or nearest-texel for
// pixel art. Enough for maps that tile: the result is filtered again by the
// mipmaps.
std::vector<uint8_t> resize_square(const gui::Image& img, int size, bool nearest) {
    std::vector<uint8_t> out(size_t(size) * size * 4);
    if (nearest) {
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                std::memcpy(&out[(size_t(y) * size + x) * 4],
                            &img.rgba[(size_t(y * img.height / size) * img.width + size_t(x * img.width / size)) * 4], 4);
        return out;
    }
    const auto texel = [&](int x, int y, int c) {
        x = std::clamp(x, 0, img.width - 1);
        y = std::clamp(y, 0, img.height - 1);
        return float(img.rgba[(size_t(y) * img.width + x) * 4 + c]);
    };
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            // Texel centres line up, as in a GPU's linear filter.
            const float sx = (x + 0.5f) * img.width / size - 0.5f, sy = (y + 0.5f) * img.height / size - 0.5f;
            const int ix = int(std::floor(sx)), iy = int(std::floor(sy));
            const float fx = sx - ix, fy = sy - iy;
            for (int c = 0; c < 4; ++c) {
                const float top = texel(ix, iy, c) * (1 - fx) + texel(ix + 1, iy, c) * fx;
                const float bottom = texel(ix, iy + 1, c) * (1 - fx) + texel(ix + 1, iy + 1, c) * fx;
                out[(size_t(y) * size + x) * 4 + c] = uint8_t(std::lround(top * (1 - fy) + bottom * fy));
            }
        }
    return out;
}

Uint32 mip_levels() {
    Uint32 n = 1;
    for (int s = SurfaceTextures::kLayerSize; s > 1; s /= 2) ++n;
    return n;
}

}  // namespace

bool SurfaceTextures::init(SDL_GPUDevice* device) {
    device_ = device;
    SDL_GPUSamplerCreateInfo si{};
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
    si.max_lod = 1000;
    sampler_ = SDL_CreateGPUSampler(device, &si);
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_NEAREST;
    nearest_ = SDL_CreateGPUSampler(device, &si);
    capacity_ = 4;
    array_ = make_array(capacity_);
    return sampler_ && nearest_ && array_;
}

void SurfaceTextures::release() {
    if (!device_) return;
    if (array_) SDL_ReleaseGPUTexture(device_, array_), array_ = nullptr;
    if (sampler_) SDL_ReleaseGPUSampler(device_, sampler_), sampler_ = nullptr;
    if (nearest_) SDL_ReleaseGPUSampler(device_, nearest_), nearest_ = nullptr;
    layers_.clear();
    pending_.clear();
    used_ = capacity_ = 0;
    device_ = nullptr;
}

SDL_GPUTexture* SurfaceTextures::make_array(int layers) {
    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D_ARRAY;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    // Colour target too, which generating mipmaps needs.
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ti.width = ti.height = Uint32(kLayerSize);
    ti.layer_count_or_depth = Uint32(layers);
    ti.num_levels = mip_levels();
    return SDL_CreateGPUTexture(device_, &ti);
}

int SurfaceTextures::layer(const std::string& content, bool pixelated) {
    if (content.empty()) return -1;
    const std::string key = pixelated ? content + "#nearest" : content;
    auto it = layers_.find(key);
    if (it != layers_.end()) return it->second;
    gui::ImageCache once;  // a cache of one, so the full-size image is freed below
    const gui::Image* img = once.get(once.find(content));
    int l = -1;
    if (img && used_ < kMaxLayers) {
        l = used_++;
        pending_.push_back({l, resize_square(*img, kLayerSize, pixelated)});
    }
    layers_[key] = l;
    return l;
}

void SurfaceTextures::upload(SDL_GPUCommandBuffer* cmd) {
    if (pending_.empty() || !array_) return;
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    if (used_ > capacity_) {
        // Grow to the next power of two and carry the old layers over.
        int grown = capacity_;
        while (grown < used_) grown *= 2;
        grown = std::min(grown, kMaxLayers);
        SDL_GPUTexture* bigger = make_array(grown);
        if (!bigger) {  // out of memory: keep what fits, draw the rest untextured
            pending_.erase(std::remove_if(pending_.begin(), pending_.end(),
                                          [&](const Pending& p) { return p.layer >= capacity_; }),
                           pending_.end());
            for (auto& [content, l] : layers_)
                if (l >= capacity_) l = -1;
            used_ = capacity_;
        } else {
            for (int l = 0; l < capacity_; ++l) {
                SDL_GPUTextureLocation from{array_, 0, Uint32(l), 0, 0, 0};
                SDL_GPUTextureLocation to{bigger, 0, Uint32(l), 0, 0, 0};
                SDL_CopyGPUTextureToTexture(copy, &from, &to, kLayerSize, kLayerSize, 1, false);
            }
            SDL_ReleaseGPUTexture(device_, array_);  // freed once the copy is done
            array_ = bigger;
            capacity_ = grown;
        }
    }
    const Uint32 bytes = Uint32(kLayerSize) * kLayerSize * 4;
    for (const Pending& p : pending_) {
        SDL_GPUTransferBufferCreateInfo tb{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes, 0};
        SDL_GPUTransferBuffer* up = SDL_CreateGPUTransferBuffer(device_, &tb);
        void* dst = up ? SDL_MapGPUTransferBuffer(device_, up, false) : nullptr;
        if (dst) {
            std::memcpy(dst, p.rgba.data(), bytes);
            SDL_UnmapGPUTransferBuffer(device_, up);
            SDL_GPUTextureTransferInfo from{up, 0, 0, 0};
            SDL_GPUTextureRegion to{};
            to.texture = array_;
            to.layer = Uint32(p.layer);
            to.w = to.h = Uint32(kLayerSize);
            to.d = 1;
            SDL_UploadToGPUTexture(copy, &from, &to, false);
        }
        if (up) SDL_ReleaseGPUTransferBuffer(device_, up);  // freed once the copy is done
    }
    pending_.clear();
    SDL_EndGPUCopyPass(copy);
    SDL_GenerateMipmapsForGPUTexture(cmd, array_);
}

}  // namespace goblocks::render
