// Reads the place into plain lists the renderer can draw: the visible parts
// in Workspace, the lighting, and where the stud grid goes.
//
// This is the only renderer file that knows about Instance and property
// names; the GPU code (renderer.cpp) sees only the structs below.
// collect_parts reads the whole place at once; the editor keeps a
// RenderScene (render_scene.hpp) instead, which only re-reads what changed.
#pragma once

#include <array>
#include <map>
#include <memory>
#include <vector>

#include "camera.hpp"
#include "engine/geometry/primitives.hpp"

namespace goblocks {
class Instance;
}

namespace goblocks::render {

// Part shapes and their meshes come from engine/geometry, the same builders
// solid modelling uses, so a part looks the same before and after a union.
using geometry::PartShape;
constexpr int kPartShapeCount = 5;

// The box a part's shape is drawn in, given its Size property: the unit
// mesh (make_part_mesh at size 1) scaled by this matches make_part_mesh at
// Size. Blocks and wedges fill Size; a Ball is as wide as the smallest axis;
// a Cylinder runs along X with a round end as wide as min(Y, Z).
Vec3 part_render_size(PartShape shape, Vec3 size);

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
    bool cast_shadow = true;  // CastShadow
    // Unions, intersections and negations have a mesh of their own, in the
    // part's frame in studs with per-vertex colours. Null for the five
    // plain shapes, which share one mesh each. size stays the part's box
    // (for picking); the renderer draws an own mesh unscaled.
    std::shared_ptr<const geometry::Mesh> mesh;
};

// Keeps each solid-modelled part's mesh between frames, so it is only
// rebuilt when something it depends on changes (Size, Color, UsePartColor,
// SmoothingAngle, or the geometry itself). Parts with the same geometry
// and the same settings (copies of one union) get the very same mesh, so
// the renderer uploads it once and draws all the copies in one instanced
// draw. With collect_parts, entries for parts not seen in a frame are
// dropped at the next one; RenderScene calls forget instead.
class MeshCache {
public:
    std::shared_ptr<const geometry::Mesh> get(const Instance& part);
    void end_frame();                    // forget parts not asked for since the last call
    void forget(const Instance* part);   // forget one part now

private:
    struct Entry {
        std::vector<float> key;
        // The operation's geometry. Held, not just compared by address, so a freed
        // geometry's address cannot be reused by a new one and match by mistake.
        std::shared_ptr<const void> data;
        std::shared_ptr<const geometry::Mesh> mesh;
        bool used = false;
    };
    void prune_shared();  // drop shared_ slots whose mesh has gone

    std::map<const Instance*, Entry> entries_;
    // Built meshes by (geometry, settings). Weak, so a mesh goes when the
    // last part using it does. The geometry's address is safe as a key: a
    // live mesh here is held by an entry, which holds the geometry alive.
    std::map<std::pair<const void*, std::vector<float>>, std::weak_ptr<const geometry::Mesh>> shared_;
};

struct SceneParts {
    std::vector<PartDraw> opaque;
    std::vector<PartDraw> transparent;  // 0 < Transparency < 1, drawn after the opaque ones
};

// Reads one instance into *out. Returns false, and draws nothing, for
// anything that is not a BasePart and for fully transparent parts. With a
// cache, a union gets its own mesh.
bool read_part(const Instance& part, MeshCache* meshes, PartDraw* out);

// The world-space box around a part as drawn (rotation included).
void part_box(const PartDraw& d, Vec3* lo, Vec3* hi);

// Every BasePart under workspace, at any depth (Models and Folders
// included). Fully transparent parts are left out.
// With a cache, unions and other operations are drawn with their own mesh;
// without one (or when it has no geometry) they are drawn as their box.
SceneParts collect_parts(const Instance& workspace, MeshCache* meshes = nullptr);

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
    bool global_shadows = true;  // Lighting.GlobalShadows: false turns sun shadows off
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
