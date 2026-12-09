#include "icons.hpp"

#include <cstring>
#include <fstream>
#include <sstream>

#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
#include <nanosvg.h>
#include <nanosvgrast.h>

namespace goblocks::editor {
namespace {

std::string read_file(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

// Lucide draws with stroke="currentColor"; NanoSVG has no notion of a
// current colour, so paint the icons white and tint them when drawing.
std::string whiten(std::string svg) {
    const std::string from = "currentColor", to = "#ffffff";
    for (size_t at = svg.find(from); at != std::string::npos; at = svg.find(from, at + to.size()))
        svg.replace(at, from.size(), to);
    return svg;
}

SDL_GPUTexture* upload(SDL_GPUDevice* device, const unsigned char* rgba, int size) {
    SDL_GPUTextureCreateInfo ti{};
    ti.type = SDL_GPU_TEXTURETYPE_2D;
    ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ti.width = ti.height = static_cast<Uint32>(size);
    ti.layer_count_or_depth = 1;
    ti.num_levels = 1;
    SDL_GPUTexture* tex = SDL_CreateGPUTexture(device, &ti);
    if (!tex) return nullptr;

    const Uint32 bytes = static_cast<Uint32>(size * size * 4);
    SDL_GPUTransferBufferCreateInfo bi{};
    bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    bi.size = bytes;
    SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(device, &bi);
    std::memcpy(SDL_MapGPUTransferBuffer(device, tb, false), rgba, bytes);
    SDL_UnmapGPUTransferBuffer(device, tb);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureTransferInfo src{};
    src.transfer_buffer = tb;
    SDL_GPUTextureRegion dst{};
    dst.texture = tex;
    dst.w = dst.h = static_cast<Uint32>(size);
    dst.d = 1;
    SDL_UploadToGPUTexture(pass, &src, &dst, false);
    SDL_EndGPUCopyPass(pass);
    SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device, tb);
    return tex;
}

}  // namespace

bool IconSet::load(SDL_GPUDevice* device, const std::filesystem::path& dir, int pixel_size,
                   std::vector<std::string>& problems) {
    device_ = device;
    std::ifstream map(dir / "icons.map");
    if (!map) {
        problems.push_back("icons.map not found in " + dir.string());
        return false;
    }
    NSVGrasterizer* rast = nsvgCreateRasterizer();
    std::vector<unsigned char> pixels(static_cast<size_t>(pixel_size * pixel_size * 4));
    std::string line;
    while (std::getline(map, line)) {
        if (auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
        std::istringstream words(line);
        std::string action, icon;
        if (!(words >> action >> icon)) continue;
        action_to_icon_[action] = icon;
        if (by_icon_.count(icon)) continue;

        std::string svg = whiten(read_file(dir / "lucide" / (icon + ".svg")));
        NSVGimage* image = svg.empty() ? nullptr : nsvgParse(svg.data(), "px", 96.0f);
        if (!image || image->width <= 0) {
            problems.push_back("icon " + icon + " could not be loaded");
            if (image) nsvgDelete(image);
            by_icon_[icon] = nullptr;
            continue;
        }
        std::fill(pixels.begin(), pixels.end(), 0);
        const float scale = static_cast<float>(pixel_size) / image->width;
        nsvgRasterize(rast, image, 0, 0, scale, pixels.data(), pixel_size, pixel_size, pixel_size * 4);
        nsvgDelete(image);
        by_icon_[icon] = upload(device, pixels.data(), pixel_size);
    }
    nsvgDeleteRasterizer(rast);
    return true;
}

void IconSet::release() {
    for (auto& [name, tex] : by_icon_)
        if (tex) SDL_ReleaseGPUTexture(device_, tex);
    by_icon_.clear();
}

ImTextureID IconSet::get(const std::string& action) const {
    auto a = action_to_icon_.find(action);
    if (a == action_to_icon_.end()) return ImTextureID{};
    auto t = by_icon_.find(a->second);
    return t == by_icon_.end() || !t->second ? ImTextureID{} : (ImTextureID)(intptr_t)t->second;
}

}  // namespace goblocks::editor
