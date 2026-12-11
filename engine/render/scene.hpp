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
#include <string>
#include <vector>

#include "camera.hpp"
#include "engine/geometry/primitives.hpp"
#include "particles.hpp"

namespace goblocks {
class Instance;
}
namespace goblocks::characters {
struct BodySkin;  // body_skin.hpp; only scene.cpp and renderer.cpp look inside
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

// How one bone of a skin has moved from the rest pose, in the skinned
// part's own frame: three rows of a 3x4 matrix, the rotation in the first
// three numbers of each row and the translation in the fourth. Laid out the
// way the skinning shader (shaders/skin.glsl) reads it.
using BoneMove = std::array<float, 12>;

// Image maps a part is drawn with (design note 0035): its MaterialVariant's,
// or a MeshPart's SurfaceAppearance's. Content ids only: the renderer loads
// the images.
struct SurfaceMaps {
    std::string color, normal, roughness, metalness;  // "" for a map not given
    // Above 0: tiled over the part, one copy per this many studs
    // (MaterialVariant). 0: laid on the mesh's own UVs (SurfaceAppearance).
    float studs_per_tile = 10;
    int alpha_mode = 3;      // Enum.AlphaMode: how the colour map's alpha is used (Opaque: not at all)
    Vec3 tint{1, 1, 1};      // SurfaceAppearance.Color
    bool pixelated = false;  // ResampleMode Pixelated: the nearest texel, no smoothing
};

// Parts at or above this Transparency cast no shadow; below it they cast a
// full one. Studio's cutoff lies between 0.6 and 0.9; 0.75 is the middle
// until a finer check narrows it.
inline constexpr float kShadowCutoff = 0.75f;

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
    bool cast_shadow = true;  // CastShadow, off at kShadowCutoff and above
    // Its SurfaceAppearance's or MaterialVariant's maps; null for a part
    // drawn with the procedural pattern of its Material alone.
    std::shared_ptr<const SurfaceMaps> surface;
    // Unions, intersections and negations have a mesh of their own, in the
    // part's frame in studs with per-vertex colours. Null for the five
    // plain shapes, which share one mesh each. size stays the part's box
    // (picking rejects against it before it tries the triangles); the
    // renderer draws an own mesh unscaled.
    std::shared_ptr<const geometry::Mesh> mesh;
    // Jointed body parts (engine/characters) have a skin instead: a rest
    // mesh in the part's frame in studs, each vertex pulled by up to four
    // bones (the rig's parts). The GPU bends it by bone_moves, one per bone
    // of the skin, which read_skin_pose refreshes every frame because the
    // bones are other parts. Drawn unscaled, like an own mesh. Null for
    // every other part.
    std::shared_ptr<const characters::BodySkin> skin;
    std::vector<BoneMove> bone_moves;
};

// How much detail a union is drawn with (RenderFidelity). Each level below
// Full merges away detail smaller than its tolerance (detail_tolerance).
enum class Detail : int { Full = 0, Medium = 1, Low = 2 };
constexpr int kDetailCount = 3;

// The level for a part with the given RenderFidelity (Enum.RenderFidelity
// value) whose box is distance studs from the camera, given the level it
// has now. Automatic: Full under 250 studs, Medium to 500, Low beyond.
// Precise: always Full. Performance: the Automatic distances halved (the
// docs only say it "drops detail as needed"; see
// docs/design/0001-render-fidelity.md). A part changes level only once it
// is kDetailMargin studs past a boundary, so it does not flicker when the
// camera sits on one.
constexpr float kDetailMargin = 10;
Detail detail_for(int32_t render_fidelity, float distance, Detail current);

// How far, in studs, a level may move the surface: 0 for Full, 0.25 for
// Medium, 1 for Low, but never more than a twentieth of the length of the
// part's size, so small unions keep their shape.
double detail_tolerance(Detail detail, Vec3 part_size);

// Distance from point to the nearest point of the box lo..hi; 0 inside it.
float distance_to_box(Vec3 point, Vec3 lo, Vec3 hi);

// Keeps each solid-modelled part's mesh between frames, so it is only
// rebuilt when something it depends on changes (Size, Color, UsePartColor,
// SmoothingAngle, or the geometry itself). Parts with the same geometry
// and the same settings (copies of one union) get the very same mesh, so
// the renderer uploads it once and draws all the copies in one instanced
// draw. With collect_parts, entries for parts not seen in a frame are
// dropped at the next one; RenderScene calls forget instead.
// Each part keeps up to one mesh per Detail level, built the first time
// that level is asked for. A level that comes out no smaller than the one
// above it (nothing to simplify) is that same mesh, so it stays in the
// same instanced draw.
class MeshCache {
public:
    std::shared_ptr<const geometry::Mesh> get(const Instance& part, Detail detail = Detail::Full);
    void end_frame();                    // forget parts not asked for since the last call
    void forget(const Instance* part);   // forget one part now

private:
    struct Entry {
        std::vector<float> key;
        // The operation's geometry. Held, not just compared by address, so a freed
        // geometry's address cannot be reused by a new one and match by mistake.
        std::shared_ptr<const void> data;
        std::array<std::shared_ptr<const geometry::Mesh>, kDetailCount> meshes;  // by Detail
        std::array<bool, kDetailCount> built{};  // meshes[i] is current (it may be null: no geometry)
        bool used = false;
    };
    void build(const Instance& part, Entry& e, int level);
    void prune_shared();  // drop shared_ slots whose mesh has gone

    std::map<const Instance*, Entry> entries_;
    // Built meshes by (geometry, settings and level). Weak, so a mesh goes when the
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
// cache, a union gets its own mesh, at the given level of detail.
bool read_part(const Instance& part, MeshCache* meshes, PartDraw* out, Detail detail = Detail::Full);

// For a part with a skin: works out d->bone_moves from where the rig's
// parts (the part's siblings) are now. Returns true when they changed.
// Does nothing, and returns false, for parts without one.
bool read_skin_pose(const Instance& part, PartDraw* d);

// How far a skinned part's vertices can reach outside its box once bent,
// in studs. A vertex follows a neighbouring part only close to their joint
// (characters' kBlendDistance) and at most half way, so a stud is plenty
// for the body sizes the presets use. Culling grows skinned parts' boxes
// by this so a bent elbow is not cut off at the edge of the view.
constexpr float kSkinBoundsPad = 1.0f;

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

// Lighting's Atmosphere child: haze and air between the camera and far
// things. Values are clamped to the ranges Studio's Properties panel allows.
struct SceneAtmosphere {
    float density = 0;   // 0..1: how quickly far parts fade into the air
    float offset = 0;    // 0..1: high values keep far silhouettes dark instead of sky-coloured
    float haze = 0;      // 0..10: how much Color tints the sky near the horizon
    float glare = 0;     // 0..10: glow around the sun (needs some haze)
    float start_distance = 0;  // studs before the air starts to show
    Vec3 color{0.784f, 0.667f, 0.424f};  // 0..1 sRGB, as stored
    Vec3 decay{0.361f, 0.235f, 0.055f};  // the tint away from the sun
};

struct SceneLighting {
    // Where the sun and moon are in the sky (core/lighting.hpp), unit vectors.
    Vec3 sun{0, 1, 0};
    Vec3 moon{0, -1, 0};
    // The light that lights parts and casts shadows: the sun by day, the
    // moon by night. Its colour already includes Brightness and how high
    // the light is (low sun is warmer and weaker).
    Vec3 sun_direction{0.3f, 0.8f, 0.5f};
    Vec3 light_color{1, 1, 1};
    float day = 1;  // 1 by day, 0 at night, in between at dawn and dusk
    Vec3 ambient{0.27f, 0.27f, 0.27f};
    Vec3 outdoor_ambient{0.27f, 0.27f, 0.27f};
    Vec3 color_shift_top{0, 0, 0};     // tint on faces turned to the light
    Vec3 color_shift_bottom{0, 0, 0};  // tint on faces turned away from it
    float brightness = 3;
    float exposure = 1;          // 2 ^ ExposureCompensation
    float shadow_softness = 0.2f;
    bool global_shadows = true;  // Lighting.GlobalShadows: false turns sun shadows off
    // Lighting's linear fog. Off when an Atmosphere is present, which
    // replaces it (our understanding of Studio; not yet checked side by side).
    bool fog = false;
    Vec3 fog_color{0.753f, 0.753f, 0.753f};
    float fog_start = 0, fog_end = 100000;
    bool has_atmosphere = false;
    SceneAtmosphere atmosphere;
    // From the Sky child, or these defaults when there is none.
    bool celestial_bodies = true;
    float sun_angular_size = 21;   // degrees, 0..60
    float moon_angular_size = 11;  // degrees, 0..60
    int star_count = 3000;         // 0..5000
};

// Reads the Lighting service and its Sky and Atmosphere children: the
// clock and latitude for the sun and moon, ambient colours, fog, exposure.
// Missing values keep the defaults.
SceneLighting read_lighting(const Instance* lighting);

// Post effects on the finished 3D image (drawn by renderer.cpp, design
// note 0034). Off unless an enabled effect of that kind is a child of
// Lighting or of the place's camera; of several, the first one found counts.
struct PostEffects {
    bool bloom = false;
    float bloom_intensity = 0.4f, bloom_size = 24, bloom_threshold = 0.95f;
    bool blur = false;
    float blur_size = 24;  // roughly the blur radius in pixels
    bool color_correction = false;
    float brightness = 0, contrast = 0, saturation = 0;
    Vec3 tint{1, 1, 1};
    bool depth_of_field = false;
    float focus_distance = 0.05f, in_focus_radius = 10, near_intensity = 0.75f, far_intensity = 0.75f;
    bool sun_rays = false;
    float sun_rays_intensity = 0.25f, sun_rays_spread = 1;
};

// Reads the post effects under Lighting and under camera (either may be
// null), Lighting's first.
PostEffects read_post_effects(const Instance* lighting, const Instance* camera);

// The nearest part hit by a ray, or nullptr. Each part is tested as the
// shape it is drawn as: a ball as a sphere, a cylinder as a cylinder, wedges
// with their slopes, and a union as the triangles of its mesh, so a click
// through the empty half of a wedge's box or a hole in a union reaches what
// is behind it. (Jointed body parts are still their boxes.)
//
// hit_distance gets how far along the ray the hit is. hit_normal gets the
// unit direction the surface faces there, in world space: the slope of a
// wedge, straight out from the centre of a ball. A ray that starts inside a
// part hits it at distance 0, and the normal is then the way back along the
// ray. Of two parts hit at the same distance, the later one in the lists
// wins.
const Instance* pick_part(const SceneParts& parts, const Ray& ray, float* hit_distance = nullptr,
                          Vec3* hit_normal = nullptr);

// Centre and radius of a sphere around the given parts' boxes, for F
// (focus). Returns false when no part is given.
bool bounding_sphere(const std::vector<const Instance*>& parts, Vec3* centre, float* radius);

// Reads a ParticleEmitter: its settings and the frame it emits from, which
// is its parent part's box or its parent attachment's point. False when it
// is not a ParticleEmitter or its parent is neither (it then emits nothing).
bool read_emitter(const Instance& emitter, EmitterDraw* out);

}  // namespace goblocks::render
