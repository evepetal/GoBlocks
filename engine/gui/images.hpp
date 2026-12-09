// Images for the on-screen interface: loading the files ImageLabels and
// ImageButtons name in their Image property, once each, for the renderer
// to upload.
//
// GoBlocks is offline, so only images on this computer load: a file path
// (absolute, or relative to the working folder) or a file:// URL.
// rbxassetid:// and http(s) ids need Roblox's servers and draw nothing;
// rbxasset:// names files inside Roblox's own install, which GoBlocks
// does not have, so they draw nothing either. Formats: whatever stb_image
// reads (PNG, JPEG, BMP, TGA, GIF's first frame).
#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace goblocks::gui {

// One decoded image: 8-bit RGBA rows, top row first, colours as stored
// (sRGB).
struct Image {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

class ImageCache {
public:
    // The id of the image at `content` (an Image property's value), loading
    // it the first time it is asked for. 0 when there is nothing to draw:
    // empty, online, unreadable or not an image. A failure is remembered,
    // so a bad path is not read again every frame.
    uint32_t find(const std::string& content);

    // The image with this id, or nullptr. Ids start at 1 and stay valid
    // for the cache's lifetime; an image's pixels never change.
    const Image* get(uint32_t id) const;

private:
    std::unordered_map<std::string, uint32_t> ids_;  // content -> id, 0 for a failure
    std::vector<Image> images_;                      // id - 1 -> image
};

// The local file a content id names, or "" for ids that are not local
// files (empty, rbxassetid://, rbxasset://, http(s)://).
std::string local_path(const std::string& content);

}  // namespace goblocks::gui
