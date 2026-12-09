// Loading interface images. See images.hpp.
#include "images.hpp"

// stb_image is compiled here and nowhere else.
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_NO_HDR    // interface images are 8-bit
#define STBI_NO_LINEAR
#include <stb_image.h>

#include <cstring>

namespace goblocks::gui {

namespace {

bool starts_with(const std::string& s, const char* prefix) { return s.rfind(prefix, 0) == 0; }

// Images larger than this on a side are refused, so one huge file cannot
// fill the GPU (the research notes Roblox caps uploads near 1024).
constexpr int kMaxSide = 4096;

}  // namespace

std::string local_path(const std::string& content) {
    if (content.empty()) return "";
    if (starts_with(content, "file://")) return content.substr(7);
    // Anything else with a scheme (rbxassetid://, rbxasset://, http://...)
    // is not a file on this computer.
    if (content.find("://") != std::string::npos) return "";
    return content;
}

uint32_t ImageCache::find(const std::string& content) {
    auto it = ids_.find(content);
    if (it != ids_.end()) return it->second;
    uint32_t id = 0;
    const std::string path = local_path(content);
    int w = 0, h = 0, channels = 0;
    // stbi_info first, so an oversized file is refused before decoding.
    if (!path.empty() && stbi_info(path.c_str(), &w, &h, &channels) && w > 0 && h > 0 && w <= kMaxSide &&
        h <= kMaxSide) {
        if (unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &channels, 4)) {
            Image img;
            img.width = w;
            img.height = h;
            img.rgba.assign(pixels, pixels + size_t(w) * size_t(h) * 4);
            stbi_image_free(pixels);
            images_.push_back(std::move(img));
            id = uint32_t(images_.size());
        }
    }
    ids_.emplace(content, id);
    return id;
}

const Image* ImageCache::get(uint32_t id) const {
    return id >= 1 && id <= images_.size() ? &images_[id - 1] : nullptr;
}

}  // namespace goblocks::gui
