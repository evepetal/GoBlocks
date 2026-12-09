// Editor icons: Lucide SVGs named in icons.map, rasterised once at start-up
// and uploaded as GPU textures for Dear ImGui.
#pragma once

#include <SDL3/SDL_gpu.h>
#include <imgui.h>

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace goblocks::editor {

class IconSet {
public:
    // Loads every icon in <dir>/icons.map from <dir>/lucide/. Missing files
    // are reported through `problems` and draw as an empty square.
    bool load(SDL_GPUDevice* device, const std::filesystem::path& dir, int pixel_size,
              std::vector<std::string>& problems);
    void release();

    // Texture for an editor action id such as "home.move"; 0 if unknown.
    ImTextureID get(const std::string& action) const;

private:
    SDL_GPUDevice* device_ = nullptr;
    std::unordered_map<std::string, SDL_GPUTexture*> by_icon_;   // lucide name -> texture
    std::unordered_map<std::string, std::string> action_to_icon_;
};

}  // namespace goblocks::editor
