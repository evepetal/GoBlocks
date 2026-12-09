// Where the editor finds its bundled data and keeps its settings.
#pragma once

#include <SDL3/SDL.h>

#include <filesystem>

namespace goblocks::editor {

// Installed data (share/goblocks next to bin/), or the source tree's assets/
// when running from a build directory.
inline std::filesystem::path data_dir() {
    namespace fs = std::filesystem;
    if (const char* base = SDL_GetBasePath()) {
        fs::path installed = fs::path(base) / ".." / "share" / "goblocks";
        if (fs::exists(installed / "icons" / "icons.map")) return installed.lexically_normal();
    }
#ifdef GOBLOCKS_SOURCE_DIR
    return fs::path(GOBLOCKS_SOURCE_DIR) / "assets";
#else
    return fs::path("assets");
#endif
}

// Per-user settings such as the panel layout. Inside the Flatpak this lands
// in ~/.var/app/<app id>/data.
inline std::filesystem::path config_dir() {
    std::filesystem::path dir = ".";
    if (char* pref = SDL_GetPrefPath("evepetal", "GoBlocks")) {
        dir = pref;
        SDL_free(pref);
    }
    return dir;
}

}  // namespace goblocks::editor
