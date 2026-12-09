// Draws the 3D view on the GPU with SDL3's GPU API: sky, parts, stud grid.
//
// The renderer draws the scene into a floating-point image (with 4x
// multisampling when the GPU offers it), runs the post effects
// (post_effects.hpp) into its own 8-bit colour texture, draws the
// interface over that, and hands the texture back; the editor shows it
// in the Viewport panel as an image. That keeps the 3D pass independent of
// Dear ImGui and of the window, so tests can render without one.
//
// Per frame: scene.cpp builds the draw lists, then render() uploads one
// instance record per part, draws the shadow casters into the sun's shadow
// map, and then issues one instanced draw per shape (and per union mesh)
// for opaque parts and one draw per transparent part, back to front.
// Skinned parts (Jointed bodies) are drawn by a second set of pipelines
// that bend each vertex by its bones on the GPU; their bone moves are
// uploaded each frame next to the instance records.
#pragma once

#include <SDL3/SDL_gpu.h>

#include <map>
#include <memory>
#include <string>

#include "camera.hpp"
#include "post_effects.hpp"
#include "engine/gui/gui_layout.hpp"
#include "engine/gui/images.hpp"
#include "engine/gui/text.hpp"
#include "scene.hpp"
#include "shadows.hpp"
#include "textures.hpp"

namespace goblocks::render {

struct FrameInput {
    const SceneParts* parts = nullptr;
    GridPlane grid;
    bool show_grid = true;
    SceneLighting lighting;
    PostEffects post;  // bloom, blur and the rest; all off by default
    const EditorCamera* camera = nullptr;
    float time = 0;  // seconds, for animated materials

    // Sun shadows. Parts in `casters` (culled to the light's view) whose
    // CastShadow is on are drawn into the shadow map; only the opaque list
    // casts. Null turns shadows off for the frame.
    const SceneParts* casters = nullptr;
    ShadowView shadow;

    // ParticleEmitter particles (particles.hpp), back to front, drawn after
    // the transparent parts. Null draws none.
    const std::vector<ParticleQuad>* particles = nullptr;

    // The on-screen interface (engine/gui), drawn over everything in list
    // order. Its rectangles are in GUI pixels; gui_scale is how many
    // output pixels one GUI pixel covers (the display's pixel density).
    // Null draws no interface.
    const gui::GuiDrawList* gui = nullptr;
    float gui_scale = 1;
    // The letters text quads point into (engine/gui/text.hpp). Uploaded
    // again only when its version changes. Null: text quads draw nothing.
    const gui::GlyphAtlas* gui_atlas = nullptr;
    // The images image quads name (engine/gui/images.hpp). Each is uploaded
    // once. Null: image quads draw nothing.
    const gui::ImageCache* gui_images = nullptr;
    // BillboardGuis and SurfaceGuis (engine/gui, design note 0032), far
    // first, drawn after the 3D scene and under the screen interface. They
    // share gui_atlas and gui_images. Null draws none.
    const std::vector<gui::WorldGui>* world_gui = nullptr;
};

// The matrix from GUI pixels to clip space for the screen interface, over
// a view gui_w by gui_h GUI pixels.
Mat4 screen_to_clip(float gui_w, float gui_h);

// The same for one world interface seen through view_projection. False
// when a billboard's anchor is behind the camera (nothing to draw).
bool world_gui_to_clip(const gui::WorldGui& w, const Mat4& view_projection, float gui_w, float gui_h, Mat4* out);

class Renderer {
public:
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;
    ~Renderer() { release(); }

    // Builds the pipelines and shape meshes. Returns false with a reason
    // when the device cannot run them (for now the shaders are SPIR-V only,
    // so Vulkan is required).
    bool init(SDL_GPUDevice* device, std::string* error);
    void release();
    bool ready() const { return device_ != nullptr; }

    // Makes sure the output texture has this size and returns it. Call it
    // while building the UI, so the image the UI draws is the texture
    // render() fills later in the same frame (resizing replaces it).
    SDL_GPUTexture* prepare(int width, int height);

    // Records the 3D pass into cmd and returns the finished colour texture
    // (R8G8B8A8, sRGB-encoded values), valid until the next render call.
    // Must be called outside any render or copy pass.
    SDL_GPUTexture* render(SDL_GPUCommandBuffer* cmd, int width, int height, const FrameInput& frame);

    static constexpr SDL_GPUTextureFormat kColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

private:
    bool ensure_targets(int width, int height);
    bool ensure_instance_capacity(size_t count);
    bool ensure_bone_capacity(size_t count);
    bool ensure_gui_capacity(size_t count);
    bool ensure_particle_capacity(size_t count);
    bool upload_mesh_buffers(SDL_GPUCopyPass* copy, const void* vertices, Uint32 vertex_bytes,
                             const uint32_t* indices, Uint32 index_bytes, SDL_GPUBuffer** vertex_buffer,
                             SDL_GPUBuffer** index_buffer);
    void upload_own_mesh(SDL_GPUCopyPass* copy, const std::shared_ptr<const geometry::Mesh>& mesh);
    void upload_skin_mesh(SDL_GPUCopyPass* copy, const std::shared_ptr<const characters::BodySkin>& skin);
    void release_unused_meshes();
    void draw_own_mesh(SDL_GPURenderPass* pass, const PartDraw& d, Uint32 first_instance, Uint32 count);
    void draw_skin_mesh(SDL_GPURenderPass* pass, const PartDraw& d, Uint32 first_instance, Uint32 count);
    void draw_batched(SDL_GPURenderPass* pass, const std::vector<const PartDraw*>& parts, Uint32 first_instance);
    void draw_skinned(SDL_GPURenderPass* pass, const std::vector<const PartDraw*>& parts, Uint32 first_instance);
    bool ensure_shadow_map();
    SDL_GPUShader* shader(const unsigned char* code, size_t size, SDL_GPUShaderStage stage,
                          Uint32 uniform_buffers, Uint32 samplers, std::string* error,
                          Uint32 storage_buffers = 0);

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* sky_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* part_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* part_blend_pipeline_ = nullptr;  // transparent parts
    SDL_GPUGraphicsPipeline* grid_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* shadow_pipeline_ = nullptr;  // depth only, into shadow_map_
    // The same three for skinned parts: skinned.vert / skinned_shadow.vert,
    // which bend each vertex by its bones before placing it.
    SDL_GPUGraphicsPipeline* skin_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* skin_blend_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* skin_shadow_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* gui_pipeline_ = nullptr;  // the screen interface, over the finished picture
    SDL_GPUGraphicsPipeline* world_gui_pipeline_ = nullptr;  // AlwaysOnTop world interfaces, in the scene image
    SDL_GPUGraphicsPipeline* gui_depth_pipeline_ = nullptr;  // world interfaces hidden behind parts
    SDL_GPUGraphicsPipeline* particle_pipeline_ = nullptr;  // premultiplied blend, depth tested only

    SDL_GPUTexture* shadow_map_ = nullptr;  // kShadowMapSize square, depth
    SDL_GPUTextureFormat shadow_format_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    SDL_GPUSampler* shadow_sampler_ = nullptr;  // compares depth in hardware

    SDL_GPUBuffer* mesh_vertices_ = nullptr;
    SDL_GPUBuffer* mesh_indices_ = nullptr;
    struct ShapeRange {
        Uint32 first_index = 0, index_count = 0;
        Sint32 vertex_offset = 0;
    } shapes_[kPartShapeCount];

    // GPU copies of unions' own meshes, keyed by the scene's mesh (which
    // MeshCache only replaces when the union changes). Dropped one frame
    // after no part uses them.
    struct OwnMesh {
        std::shared_ptr<const geometry::Mesh> keep;
        SDL_GPUBuffer* vertices = nullptr;
        SDL_GPUBuffer* indices = nullptr;
        Uint32 index_count = 0;
        bool used = false;
    };
    std::map<const geometry::Mesh*, OwnMesh> own_meshes_;

    // GPU copies of skins' rest meshes with their bone indices and weights,
    // keyed by the skin. A skin never changes once built, and clones of a
    // rig share theirs, so each is uploaded once. Dropped like own meshes.
    struct SkinMesh {
        std::shared_ptr<const characters::BodySkin> keep;
        SDL_GPUBuffer* vertices = nullptr;
        SDL_GPUBuffer* indices = nullptr;
        Uint32 index_count = 0;
        bool used = false;
    };
    std::map<const characters::BodySkin*, SkinMesh> skin_meshes_;

    // Every skinned part's bone moves for this frame (BoneMove, 48 bytes
    // each), read by skin.glsl as a storage buffer.
    SDL_GPUBuffer* bones_ = nullptr;
    SDL_GPUTransferBuffer* bone_upload_ = nullptr;
    size_t bone_capacity_ = 0;

    // The interface's quads for this frame (GuiInstance in renderer.cpp).
    SDL_GPUBuffer* gui_instances_ = nullptr;
    SDL_GPUTransferBuffer* gui_upload_ = nullptr;
    size_t gui_capacity_ = 0;
    SDL_GPUTexture* glyph_atlas_ = nullptr;   // R8, GlyphAtlas::kSize square
    SDL_GPUSampler* glyph_sampler_ = nullptr;
    uint64_t glyph_version_ = 0;              // the atlas version last uploaded
    // One RGBA texture per interface image, by ImageCache id. Images never
    // change, so each is uploaded once and kept while the renderer lives.
    std::map<uint32_t, SDL_GPUTexture*> gui_images_;

    // MaterialVariant maps, one texture array for every part (textures.hpp).
    SurfaceTextures surface_textures_;

    // This frame's particle quads (ParticleQuad).
    SDL_GPUBuffer* particle_instances_ = nullptr;
    SDL_GPUTransferBuffer* particle_upload_ = nullptr;
    size_t particle_capacity_ = 0;

    SDL_GPUBuffer* instances_ = nullptr;
    SDL_GPUTransferBuffer* instance_upload_ = nullptr;
    size_t instance_capacity_ = 0;

    SDL_GPUTextureFormat depth_format_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    SDL_GPUSampleCount samples_ = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* scene_ = nullptr;          // the 3D view, linear, distance in alpha (kSceneFormat)
    SDL_GPUTexture* scene_msaa_ = nullptr;     // multisampled, resolved into scene_
    SDL_GPUTexture* depth_ = nullptr;
    SDL_GPUTexture* color_ = nullptr;          // what the editor shows: scene_ after the post effects, then the interface
    PostEffectPasses post_;
    int width_ = 0, height_ = 0;
};

}  // namespace goblocks::render
