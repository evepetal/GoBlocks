// Meshes from 3D model files: OBJ (.obj) and glTF (.gltf, .glb). Used by
// MeshPart and SpecialMesh (the MeshId property) and the editor's Import
// button. See docs/design/0015-mesh-import.md.
//
// GoBlocks is offline, so only files on this computer load: a path
// (absolute, or relative to the working folder) or a file:// URL. Roblox
// asset ids (rbxassetid://, rbxasset://) and web addresses load nothing, and
// a part with such a mesh is drawn as its box.
#pragma once

#include <memory>
#include <string>

#include "mesh.hpp"

namespace goblocks::geometry {

// One file's geometry, centred on its bounding box. One file unit is one
// stud; the axes are the file's own (OBJ and glTF are both Y up).
struct MeshFile {
    Mesh mesh;         // colours are the file's vertex and material colours, white when it has none
    Vector3 size;      // the bounding box's size, in studs
};

// The documented per-mesh triangle limit. Bigger meshes still load; the
// editor warns about them.
inline constexpr size_t kMeshTriangleLimit = 20000;

// Reads one file, chosen by its extension (.obj, .gltf or .glb, any case).
// On failure returns null and sets *error to a sentence for Output; on
// success *error is empty.
std::shared_ptr<const MeshFile> load_mesh_file(const std::string& path, std::string* error);

// The mesh a MeshId names, read the first time it is asked for and then
// kept for the rest of the run. Null for anything that is not a readable
// local mesh file; a failure is remembered so a bad path is not read again
// every frame. Safe to call from several threads.
// shortcut: a file changed on disk is not re-read until GoBlocks restarts;
// add a reload when an asset manager lands.
std::shared_ptr<const MeshFile> find_mesh_file(const std::string& content);

// The local file a content id names, or "" for ids that are not local files
// (empty, rbxassetid://, rbxasset://, http(s)://).
std::string mesh_file_path(const std::string& content);

}  // namespace goblocks::geometry
