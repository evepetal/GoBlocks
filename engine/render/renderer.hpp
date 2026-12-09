// Draws the 3D view on the GPU with SDL3's GPU API: sky, parts, stud grid.
//
// The renderer draws into its own colour texture (with 4x multisampling
// when the GPU offers it) and hands that texture back; the editor shows it
// in the Viewport panel as an image. That keeps the 3D pass independent of
// Dear ImGui and of the window, so tests can render without one.
//
// Per frame: scene.cpp builds the draw lists, then render() uploads one
// instance record per part, draws the shadow casters into the sun's shadow
// map, and then issues one instanced draw per shape (and per union mesh)
// for opaque parts and one draw per transparent part, back to front.
#pragma once

#include <SDL3/SDL_gpu.h>

#include <map>
#include <memory>
#include <string>

#include "camera.hpp"
#include "scene.hpp"
#include "shadows.hpp"

namespace goblocks::render {

struct FrameInput {
    const SceneParts* parts = nullptr;
    GridPlane grid;
    bool show_grid = true;
    SceneLighting lighting;
    const EditorCamera* camera = nullptr;
    float time = 0;  // seconds, for animated materials

    // Sun shadows. Parts in `casters` (culled to the light's view) whose
    // CastShadow is on are drawn into the shadow map; only the opaque list
    // casts. Null turns shadows off for the frame.
    const SceneParts* casters = nullptr;
    ShadowView shadow;
};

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
    void upload_own_mesh(SDL_GPUCopyPass* copy, const std::shared_ptr<const geometry::Mesh>& mesh);
    void release_unused_meshes();
    void draw_own_mesh(SDL_GPURenderPass* pass, const PartDraw& d, Uint32 first_instance, Uint32 count);
    void draw_batched(SDL_GPURenderPass* pass, const std::vector<const PartDraw*>& parts, Uint32 first_instance);
    bool ensure_shadow_map();
    SDL_GPUShader* shader(const unsigned char* code, size_t size, SDL_GPUShaderStage stage,
                          Uint32 uniform_buffers, Uint32 samplers, std::string* error);

    SDL_GPUDevice* device_ = nullptr;
    SDL_GPUGraphicsPipeline* sky_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* part_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* part_blend_pipeline_ = nullptr;  // transparent parts
    SDL_GPUGraphicsPipeline* grid_pipeline_ = nullptr;
    SDL_GPUGraphicsPipeline* shadow_pipeline_ = nullptr;  // depth only, into shadow_map_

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

    SDL_GPUBuffer* instances_ = nullptr;
    SDL_GPUTransferBuffer* instance_upload_ = nullptr;
    size_t instance_capacity_ = 0;

    SDL_GPUTextureFormat depth_format_ = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    SDL_GPUSampleCount samples_ = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* color_ = nullptr;          // what the editor shows
    SDL_GPUTexture* color_msaa_ = nullptr;     // multisampled, resolved into color_
    SDL_GPUTexture* depth_ = nullptr;
    int width_ = 0, height_ = 0;
};

}  // namespace goblocks::render
