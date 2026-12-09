// Renders a small scene offscreen on the GPU and checks the pixels: the sky
// is sky-coloured, parts show their colours where the camera says they
// should be, and Neon glows. Exits with 77 (CTest "skipped") when there is
// no Vulkan device, such as in the Flatpak build sandbox.
//
// Set GOBLOCKS_RENDER_OUT=path.ppm to save the picture for a look.
#include <SDL3/SDL.h>

#include <cstdlib>
#include <vector>

#include "check.hpp"
#include "engine/core/instance.hpp"
#include "engine/render/renderer.hpp"

using namespace goblocks;
using namespace goblocks::render;

namespace {

constexpr int kWidth = 640, kHeight = 360;

Instance* add(const char* cls, Instance* parent, goblocks::Vector3 size, goblocks::Vector3 pos, Color3 color) {
    auto i = Instance::create(cls, Access::Engine);
    i->set_parent(parent);
    i->set("Size", size);
    CFrame cf;
    cf.pos = pos;
    i->set("CFrame", cf);
    i->set("Color", color);
    return i.get();
}

struct Pixel {
    int r, g, b;
};

}  // namespace

int main() {
    // No window is needed; the offscreen video driver keeps SDL from looking
    // for a display.
    SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "offscreen");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::fprintf(stderr, "skipped: SDL_Init failed: %s\n", SDL_GetError());
        return 77;
    }
    SDL_GPUDevice* device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, nullptr);
    if (!device) {
        std::fprintf(stderr, "skipped: no Vulkan device: %s\n", SDL_GetError());
        SDL_Quit();
        return 77;
    }
    std::fprintf(stderr, "GPU driver: %s\n", SDL_GetGPUDeviceDriver(device));

    auto game = Instance::create("DataModel", Access::Engine);
    auto ws_owner = Instance::create("Workspace", Access::Engine);
    ws_owner->set_parent(game.get());
    Instance* ws = ws_owner.get();
    Instance* base = add("Part", ws, {512, 16, 512}, {0, -8, 0}, {0.36f, 0.36f, 0.41f});
    base->set("Name", std::string("Baseplate"));
    add("SpawnLocation", ws, {12, 1, 12}, {0, 0.5f, 0}, {0.64f, 0.64f, 0.65f});
    Instance* red = add("Part", ws, {4, 4, 4}, {-10, 2, 0}, {0.9f, 0.1f, 0.1f});
    Instance* ball = add("Part", ws, {4, 4, 4}, {10, 2, 0}, {0.1f, 0.3f, 0.9f});
    ball->set("Shape", EnumValue{"PartType", 0});
    Instance* cyl = add("Part", ws, {6, 3, 3}, {0, 1.5f, -12}, {0.95f, 0.75f, 0.1f});
    cyl->set("Shape", EnumValue{"PartType", 2});
    cyl->set("Material", EnumValue{"Material", 512});  // Wood
    add("WedgePart", ws, {4, 3, 6}, {-10, 1.5f, -12}, {0.2f, 0.7f, 0.2f});
    add("CornerWedgePart", ws, {4, 3, 4}, {10, 1.5f, -12}, {0.6f, 0.3f, 0.8f});
    Instance* neon = add("Part", ws, {2, 6, 2}, {-18, 3, -6}, {0.1f, 1.0f, 0.9f});
    neon->set("Material", EnumValue{"Material", 288});
    Instance* glass = add("Part", ws, {6, 4, 1}, {14, 2, 8}, {0.6f, 0.8f, 1.0f});
    glass->set("Transparency", 0.6);
    Instance* bricks = add("Part", ws, {8, 4, 1}, {-2, 2, 8}, {0.65f, 0.3f, 0.2f});
    bricks->set("Material", EnumValue{"Material", 848});
    auto lighting = Instance::create("Lighting", Access::Engine);
    lighting->set_parent(game.get());

    Renderer renderer;
    std::string error;
    if (!renderer.init(device, &error)) {
        std::fprintf(stderr, "FAIL: renderer init: %s\n", error.c_str());
        return 1;
    }
    EditorCamera camera;
    camera.look_at({0, 16, 30}, {0, 0, -3});
    const SceneParts parts = collect_parts(*ws);
    FrameInput frame;
    frame.parts = &parts;
    frame.grid = find_grid_plane(*ws);
    frame.lighting = read_lighting(lighting.get());
    frame.camera = &camera;

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUTexture* image = renderer.render(cmd, kWidth, kHeight, frame);
    CHECK(image != nullptr);
    SDL_GPUTransferBufferCreateInfo tb{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, kWidth * kHeight * 4, 0};
    SDL_GPUTransferBuffer* download = SDL_CreateGPUTransferBuffer(device, &tb);
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTextureRegion region{};
    region.texture = image;
    region.w = kWidth;
    region.h = kHeight;
    region.d = 1;
    SDL_GPUTextureTransferInfo dst{download, 0, 0, 0};
    SDL_DownloadFromGPUTexture(copy, &region, &dst);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
    SDL_WaitForGPUFences(device, true, &fence, 1);
    SDL_ReleaseGPUFence(device, fence);

    const auto* px = static_cast<const unsigned char*>(SDL_MapGPUTransferBuffer(device, download, false));
    std::vector<unsigned char> rgba(px, px + kWidth * kHeight * 4);
    SDL_UnmapGPUTransferBuffer(device, download);

    if (const char* out = std::getenv("GOBLOCKS_RENDER_OUT")) {
        if (FILE* f = std::fopen(out, "wb")) {
            std::fprintf(f, "P6\n%d %d\n255\n", kWidth, kHeight);
            for (int i = 0; i < kWidth * kHeight; ++i) std::fwrite(&rgba[size_t(i) * 4], 1, 3, f);
            std::fclose(f);
        }
    }

    // Where a world point lands in the picture (row 0 at the top).
    const Mat4 vp = camera.projection(float(kWidth) / kHeight) * camera.view();
    auto at = [&](Vec3 world) {
        const Vec3 ndc = transform_point(vp, world);
        const int x = int((ndc.x * 0.5f + 0.5f) * kWidth), y = int((0.5f - ndc.y * 0.5f) * kHeight);
        const unsigned char* p = &rgba[(size_t(y) * kWidth + x) * 4];
        return Pixel{p[0], p[1], p[2]};
    };
    auto pixel = [&](int x, int y) {
        const unsigned char* p = &rgba[(size_t(y) * kWidth + x) * 4];
        return Pixel{p[0], p[1], p[2]};
    };

    const Pixel sky = pixel(kWidth / 2, 2);
    std::fprintf(stderr, "sky %d %d %d\n", sky.r, sky.g, sky.b);
    CHECK(sky.b > 150 && sky.b > sky.r);
    const Pixel r = at({-10, 4, 0});  // top face of the red block
    std::fprintf(stderr, "red %d %d %d\n", r.r, r.g, r.b);
    CHECK(r.r > 120 && r.r > 2 * r.g && r.r > 2 * r.b);
    const Pixel b = at({10, 2, 2});  // front of the blue ball
    std::fprintf(stderr, "ball %d %d %d\n", b.b, b.g, b.r);
    CHECK(b.b > 120 && b.b > 2 * b.r);
    const Pixel y = at({0, 1.5f, -10.5f});  // front cap of the yellow cylinder
    std::fprintf(stderr, "cylinder %d %d %d\n", y.r, y.g, y.b);
    CHECK(y.r > 120 && y.g > 80 && y.b < y.g / 2);
    const Pixel n = at({-18, 3, -5});  // Neon is bright whatever the lighting
    std::fprintf(stderr, "neon %d %d %d\n", n.r, n.g, n.b);
    CHECK(n.g > 220 && n.b > 200);
    const Pixel w = at({-10, 1, -12});  // on the wedge's slope
    std::fprintf(stderr, "wedge %d %d %d\n", w.r, w.g, w.b);
    CHECK(w.g > 100 && w.g > 2 * w.r);
    const Pixel grey = at({-40, 0, 0});  // baseplate
    std::fprintf(stderr, "baseplate %d %d %d\n", grey.r, grey.g, grey.b);
    CHECK(std::abs(grey.r - grey.g) < 20 && grey.r > 40 && grey.r < 200);

    SDL_ReleaseGPUTransferBuffer(device, download);
    renderer.release();
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
