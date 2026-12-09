// Reads the place into plain lists the renderer can draw: the visible parts
// in Workspace, the lighting, and where the stud grid goes.
//
// This is the only renderer file that knows about Instance and property
// names; the GPU code (renderer.cpp) sees only the structs below. The lists
// are rebuilt every frame, which is cheap at editor scene sizes and means
// no change tracking is needed yet.
#pragma once

#include <array>
#include <vector>

#include "camera.hpp"
#include "part_mesh.hpp"

namespace goblocks {
class Instance;
}

namespace goblocks::render {

// A flat picture drawn on a part's top face.
enum class TopMark : int { None = 0, Spawn = 1 };

struct PartDraw {
    const Instance* source = nullptr;
    PartShape shape = PartShape::Block;
    Vec3 position;
    std::array<float, 9> rotation{1, 0, 0, 0, 1, 0, 0, 0, 1};  // row-major, as CFrame stores it
    Vec3 size;               // render size (part_render_size), not the Size property
    Vec3 color{0.64f, 0.64f, 0.65f};
    float transparency = 0;  // 0..1
    float reflectance = 0;   // 0..1
    int32_t material = 256;  // Enum.Material value
    TopMark mark = TopMark::None;
};

struct SceneParts {
    std::vector<PartDraw> opaque;
    std::vector<PartDraw> transparent;  // 0 < Transparency < 1, drawn after the opaque ones
};

// Every BasePart under workspace, at any depth (Models and Folders
// included). Fully transparent parts are left out.
SceneParts collect_parts(const Instance& workspace);

struct GridPlane {
    float y = 0;                          // height of the grid
    float min_x = -1024, max_x = 1024;
    float min_z = -1024, max_z = 1024;
};

// The stud grid lies on top of the part called "Baseplate" in Workspace,
// clipped to its edges, like the grid texture on Studio's baseplate. With
// no baseplate it lies on the ground plane (Y = 0).
GridPlane find_grid_plane(const Instance& workspace);

struct SceneLighting {
    Vec3 sun_direction{0.3f, 0.8f, 0.5f};  // unit vector toward the sun
    Vec3 ambient{0.27f, 0.27f, 0.27f};
    Vec3 outdoor_ambient{0.27f, 0.27f, 0.27f};
    float brightness = 3;
};

// Reads the Lighting service (Ambient, OutdoorAmbient, Brightness and
// ClockTime for the sun's position). Missing values keep the defaults.
SceneLighting read_lighting(const Instance* lighting);

// The nearest part hit by a ray, or nullptr. Parts are treated as their
// boxes, which is close enough for clicking on them in the editor.
const Instance* pick_part(const SceneParts& parts, const Ray& ray, float* hit_distance = nullptr);

// Centre and radius of a sphere around the given parts' boxes, for F
// (focus). Returns false when no part is given.
bool bounding_sphere(const std::vector<const Instance*>& parts, Vec3* centre, float* radius);

}  // namespace goblocks::render
