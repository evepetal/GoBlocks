// Renders a small scene offscreen on the GPU and checks the pixels: the sky
// is sky-coloured, parts show their colours where the camera says they
// should be, and Neon glows. Exits with 77 (CTest "skipped") when there is
// no Vulkan device, such as in the Flatpak build sandbox.
//
// Set GOBLOCKS_RENDER_OUT=path.ppm to save the picture for a look.
#include <SDL3/SDL.h>

#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "check.hpp"
#include "engine/characters/rig_presets.hpp"
#include "engine/core/instance.hpp"
#include "engine/geometry/cframe_math.hpp"
#include "engine/gui/gui_layout.hpp"
#include "engine/gui/images.hpp"
#include "engine/gui/text.hpp"
#include "engine/modeling/solid_modeling.hpp"
#include "engine/render/render_scene.hpp"
#include "engine/render/renderer.hpp"
#include "engine/render/post_effects.hpp"
#include "engine/render/shadows.hpp"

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
    // A pillar whose shadow falls on open baseplate. The default sun
    // (ClockTime 14, latitude 0) shines from -X, up and -Z, so the shadow
    // of its middle lands about (+3.5, 0, +3) from its foot.
    Instance* pillar = add("Part", ws, {2, 12, 2}, {-26, 6, 14}, {0.8f, 0.8f, 0.8f});
    Instance* bricks = add("Part", ws, {8, 4, 1}, {-2, 2, 8}, {0.65f, 0.3f, 0.2f});
    bricks->set("Material", EnumValue{"Material", 848});
    // A union of a block and a ball, drawn from its own mesh with each
    // source part's colour kept.
    Instance* ua = add("Part", ws, {4, 4, 4}, {20, 2, -4}, {0.95f, 0.55f, 0.1f});
    Instance* ub = add("Part", ws, {5, 5, 5}, {22, 3, -4}, {0.95f, 0.55f, 0.1f});
    ub->set("Shape", EnumValue{"PartType", 0});
    const modeling::OperationResult onion = modeling::union_parts({ua, ub});
    CHECK(onion.result != nullptr);
    if (onion.result) {
        onion.result->set_parent(ws);
        ua->set_parent(nullptr);
        ub->set_parent(nullptr);
    }
    // A copy of the union, 44 studs to the left. It shares the union's mesh,
    // so both are one instanced draw; each must still land in its own place.
    std::shared_ptr<Instance> onion_copy;
    if (onion.result) {
        onion_copy = onion.result->clone(Access::Engine);
        CFrame cf = std::get<CFrame>(onion_copy->get("CFrame", Access::Engine));
        cf.pos.x -= 44;
        onion_copy->set("CFrame", cf);
        onion_copy->set_parent(ws);
    }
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
    // Renders one workspace and reads the picture back as RGBA rows.
    const gui::GuiDrawList* gui_override = nullptr;  // an interface to draw over the scene
    const gui::GlyphAtlas* gui_atlas_override = nullptr;  // its letters
    const gui::ImageCache* gui_images_override = nullptr;  // and images
    const std::vector<gui::WorldGui>* world_gui_override = nullptr;  // BillboardGuis and SurfaceGuis
    const std::vector<ParticleQuad>* particles_override = nullptr;  // particles to draw
    auto draw = [&](Instance& workspace) {
        // Through the same path as the editor: a render scene, culled to the camera.
        RenderScene scene;
        scene.attach(&workspace);
        scene.update();
        SceneParts parts, casters;
        scene.cull(camera.projection(float(kWidth) / kHeight) * camera.view(), &parts);
        FrameInput frame;
        frame.parts = &parts;
        frame.grid = find_grid_plane(workspace);
        frame.lighting = read_lighting(lighting.get());
        frame.post = read_post_effects(lighting.get(), nullptr);
        frame.camera = &camera;
        frame.shadow = fit_shadow_view(camera, float(kWidth) / kHeight, frame.lighting.sun_direction);
        scene.cull(frame.shadow.view_projection, &casters);
        frame.casters = &casters;
        frame.gui = gui_override;
        frame.gui_atlas = gui_atlas_override;
        frame.gui_images = gui_images_override;
        frame.world_gui = world_gui_override;
        frame.gui_scale = 2;
        frame.particles = particles_override;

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
        SDL_ReleaseGPUTransferBuffer(device, download);
        return rgba;
    };
    std::vector<unsigned char> rgba = draw(*ws);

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
    CHECK(w.g > 80 && w.g > 2 * w.r);  // the afternoon sun is behind the camera's left shoulder
    const Pixel u = at({22, 5.4f, -4});  // top of the union's ball half
    std::fprintf(stderr, "union %d %d %d\n", u.r, u.g, u.b);
    CHECK(u.r > 150 && u.g > 60 && u.b < u.g);
    const Pixel uc = at({22 - 44, 5.4f, -4});  // the same spot on the copy
    std::fprintf(stderr, "union copy %d %d %d\n", uc.r, uc.g, uc.b);
    CHECK(uc.r > 150 && uc.g > 60 && uc.b < uc.g);
    const Pixel grey = at({-40, 0, 0});  // baseplate
    std::fprintf(stderr, "baseplate %d %d %d\n", grey.r, grey.g, grey.b);
    CHECK(std::abs(grey.r - grey.g) < 20 && grey.r > 40 && grey.r < 200);

    // Sun shadows: the ground behind the pillar is darker than open ground
    // nearby, and lit again with CastShadow off.
    const Vec3 shade_spot{-22.5f, 0, 17}, open_spot{-30, 0, 18};
    const Pixel shade = at(shade_spot), open = at(open_spot);
    std::fprintf(stderr, "shadow %d %d %d, open ground %d %d %d\n", shade.r, shade.g, shade.b, open.r, open.g,
                 open.b);
    CHECK(shade.r + 15 < open.r);
    pillar->set("CastShadow", false);
    rgba = draw(*ws);
    const Pixel unshaded = at(shade_spot);
    std::fprintf(stderr, "CastShadow off %d %d %d\n", unshaded.r, unshaded.g, unshaded.b);
    // (Compared with the same spot: the sun's highlight on the baseplate
    // makes open ground brighter toward +X and +Z.)
    CHECK(unshaded.r > shade.r + 30);
    // Transparency: a full shadow below the cutoff, none at or above it.
    pillar->set("CastShadow", true);
    pillar->set("Transparency", 0.6);
    rgba = draw(*ws);
    const Pixel see_through = at(shade_spot);
    std::fprintf(stderr, "shadow at Transparency 0.6 %d %d %d\n", see_through.r, see_through.g, see_through.b);
    CHECK(std::abs(see_through.r - shade.r) < 10);
    pillar->set("Transparency", 0.9);
    rgba = draw(*ws);
    const Pixel faint = at(shade_spot);
    std::fprintf(stderr, "shadow at Transparency 0.9 %d %d %d\n", faint.r, faint.g, faint.b);
    CHECK(faint.r > shade.r + 30);
    pillar->set("Transparency", 0.0);

    // A MaterialVariant's colour map (design note 0035), tinted by Color:
    // a white block named to a variant with a green map draws green.
    {
        const std::string map = (std::filesystem::temp_directory_path() / "goblocks_render_variant.ppm").string();
        if (FILE* f = std::fopen(map.c_str(), "wb")) {
            std::fprintf(f, "P6\n2 2\n255\n");
            for (int i = 0; i < 4; ++i) std::fwrite("\x20\xe0\x20", 1, 3, f);
            std::fclose(f);
        }
        auto service = Instance::create("MaterialService", Access::Engine);
        service->set_parent(game.get());
        auto variant = Instance::create("MaterialVariant", Access::Engine);
        variant->set("Name", std::string("Moss"));
        variant->set("ColorMap", map);
        variant->set_parent(service.get());
        red->set("Color", Color3{1, 1, 1});
        red->set("MaterialVariant", std::string("Moss"));
        rgba = draw(*ws);
        const Pixel moss = at({-10, 4, 0});
        std::fprintf(stderr, "variant %d %d %d\n", moss.r, moss.g, moss.b);
        CHECK(moss.g > 100 && moss.g > 2 * moss.r && moss.g > 2 * moss.b);
        red->set("MaterialVariant", std::string(""));
        red->set("Color", Color3{0.9f, 0.1f, 0.1f});
        service->set_parent(nullptr);
    }
    // A SurfaceAppearance on a MeshPart follows the mesh's UVs: a flat quad
    // facing the camera, mapped with an image red on the left and blue on
    // the right.
    {
        const auto dir = std::filesystem::temp_directory_path();
        const std::string image = (dir / "goblocks_render_appearance.ppm").string();
        if (FILE* f = std::fopen(image.c_str(), "wb")) {
            std::fprintf(f, "P6\n2 1\n255\n");
            std::fwrite("\xe0\x10\x10\x10\x10\xe0", 1, 6, f);
            std::fclose(f);
        }
        const std::string obj = (dir / "goblocks_render_quad.obj").string();
        if (FILE* f = std::fopen(obj.c_str(), "wb")) {
            std::fprintf(f, "v -4 -2 0\nv 4 -2 0\nv 4 2 0\nv -4 2 0\nvt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\nvn 0 0 1\n"
                            "f 1/1/1 2/2/1 3/3/1 4/4/1\n");
            std::fclose(f);
        }
        Instance* quad = add("MeshPart", ws, {8, 4, 0.2f}, {0, 10, 0}, {1, 1, 1});
        quad->set("MeshId", obj, Access::Engine);
        auto look = Instance::create("SurfaceAppearance", Access::Engine);
        look->set("ColorMap", image);
        look->set_parent(quad);
        rgba = draw(*ws);
        const Pixel left = at({-3, 10, 0}), right = at({3, 10, 0});
        std::fprintf(stderr, "appearance left %d %d %d, right %d %d %d\n", left.r, left.g, left.b, right.r, right.g,
                     right.b);
        CHECK(left.r > 2 * left.b && right.b > 2 * right.r);
        quad->set_parent(nullptr);
    }

    // Lighting's fog: with FogEnd short of the baseplate spot, it takes
    // FogColor; an Atmosphere replaces the fog, so adding one clears it.
    lighting->set("FogEnd", 20.0);
    lighting->set("FogColor", Color3{1.0f, 0.0f, 1.0f});
    rgba = draw(*ws);
    const Pixel fogged = at({-40, 0, 0});
    std::fprintf(stderr, "fogged baseplate %d %d %d\n", fogged.r, fogged.g, fogged.b);
    CHECK(fogged.r > 200 && fogged.g < 15 && fogged.b > 200);  // the stud grid still shows a little
    auto air = Instance::create("Atmosphere", Access::Engine);
    air->set_parent(lighting.get());
    rgba = draw(*ws);
    const Pixel aired = at({-40, 0, 0});
    std::fprintf(stderr, "baseplate with an Atmosphere %d %d %d\n", aired.r, aired.g, aired.b);
    CHECK(std::abs(aired.r - aired.g) < 30);
    air->set_parent(nullptr);
    lighting->set("FogEnd", 100000.0);

    // Midnight: the sky goes dark and the parts are lit only dimly.
    lighting->set("ClockTime", 0.0);
    rgba = draw(*ws);
    const Pixel night = pixel(kWidth / 2, 2);
    const Pixel night_ground = at({-40, 0, 0});
    std::fprintf(stderr, "night sky %d %d %d, baseplate %d %d %d\n", night.r, night.g, night.b, night_ground.r,
                 night_ground.g, night_ground.b);
    CHECK(night.b < 80 && night.b + 60 < sky.b);
    CHECK(night_ground.r + 20 < grey.r);
    lighting->set("ClockTime", 14.0);

    // Post effects. How busy a row of the picture is: the sum of the steps
    // between neighbouring pixels, which blurring lowers.
    auto busy = [&](int row) {
        long sum = 0;
        for (int x = 1; x < kWidth; ++x) {
            const Pixel a = pixel(x - 1, row), b = pixel(x, row);
            sum += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
        }
        return sum;
    };
    CHECK(post_levels(24) == 4 && post_levels(0) == 1 && post_levels(1e6f) == PostEffectPasses::kMaxLevels);
    rgba = draw(*ws);
    const long sharp = busy(kHeight / 2);
    const Vec3 beside_neon{-16.2f, 4.5f, -6};  // just right of the Neon pillar
    const Pixel plain = at(beside_neon);
    auto add_effect = [&](const char* cls) {
        auto e = Instance::create(cls, Access::Engine);
        e->set_parent(lighting.get());
        return e;
    };
    {
        // Bloom: Neon glows past its edges.
        auto bloom = add_effect("BloomEffect");
        rgba = draw(*ws);
        const Pixel glow = at(beside_neon);
        std::fprintf(stderr, "beside neon %d %d %d, with bloom %d %d %d\n", plain.r, plain.g, plain.b, glow.r,
                     glow.g, glow.b);
        CHECK(glow.g > plain.g + 8 && glow.b > plain.b + 8);
        bloom->set("Enabled", false);  // a disabled effect does nothing
        rgba = draw(*ws);
        CHECK(std::abs(at(beside_neon).g - plain.g) < 3);
        bloom->set_parent(nullptr);
    }
    {
        // ColorCorrection: Brightness lifts everything, TintColor tints it.
        auto cc = add_effect("ColorCorrectionEffect");
        cc->set("Brightness", 0.2);
        cc->set("TintColor", Color3{1, 0.5f, 1});
        rgba = draw(*ws);
        const Pixel lifted = at({-40, 0, 0});
        std::fprintf(stderr, "baseplate with colour correction %d %d %d\n", lifted.r, lifted.g, lifted.b);
        CHECK(lifted.r > grey.r + 30 && lifted.g < lifted.r * 0.6);
        cc->set_parent(nullptr);
    }
    {
        // Blur softens the whole view but not the interface (checked below
        // with the interface tests, which run with no effects).
        auto blur = add_effect("BlurEffect");
        rgba = draw(*ws);
        const long blurred = busy(kHeight / 2);
        std::fprintf(stderr, "row detail %ld sharp, %ld blurred\n", sharp, blurred);
        CHECK(blurred * 2 < sharp);
        blur->set_parent(nullptr);
    }
    {
        // Depth of field: with everything inside InFocusRadius nothing
        // changes; focused close to the camera, the rest blurs.
        auto dof = add_effect("DepthOfFieldEffect");
        dof->set("InFocusRadius", 500.0);
        rgba = draw(*ws);
        const long focused = busy(kHeight / 2);
        dof->set("InFocusRadius", 2.0);
        rgba = draw(*ws);
        const long unfocused = busy(kHeight / 2);
        std::fprintf(stderr, "row detail in focus %ld, out of focus %ld\n", focused, unfocused);
        CHECK(std::labs(focused - sharp) * 20 < sharp && unfocused * 10 < sharp * 8);
        dof->set_parent(nullptr);
    }
    {
        // Sun rays: the sun is above the top of this view; the sky near the
        // top gets no darker, and nothing else breaks.
        auto rays = add_effect("SunRaysEffect");
        rays->set("Intensity", 1.0);
        rgba = draw(*ws);
        const Pixel rayed = pixel(kWidth / 2, 2);
        std::fprintf(stderr, "sky with sun rays %d %d %d\n", rayed.r, rayed.g, rayed.b);
        CHECK(rayed.r >= sky.r && rayed.b >= sky.b - 2);
        rays->set_parent(nullptr);
    }

    // A place with no plain shape but blocks: the union comes straight after
    // the blocks in the draw order and must still be drawn from its own mesh,
    // not as a one-stud block. Its ball half sticks out above the cube half.
    {
        auto ws2 = Instance::create("Workspace", Access::Engine);
        add("Part", ws2.get(), {512, 16, 512}, {0, -8, 0}, {0.36f, 0.36f, 0.41f});
        if (onion.result) onion.result->set_parent(ws2.get());
        rgba = draw(*ws2);
        const Pixel top = at({22, 5.4f, -4});
        std::fprintf(stderr, "union among blocks %d %d %d\n", top.r, top.g, top.b);
        CHECK(top.r > 150 && top.g > 60 && top.b < top.g);
    }

    // A Jointed rig with its right arm raised sideways: drawn from its skins
    // by the skinning pipelines, the arm lands where its parts went, and
    // the place it hung from is empty again.
    {
        auto ws3 = Instance::create("Workspace", Access::Engine);
        add("Part", ws3.get(), {512, 16, 512}, {0, -8, 0}, {0.36f, 0.36f, 0.41f});
        auto rig = characters::build_rig(characters::RigPreset::Jointed);
        rig->set_parent(ws3.get());
        // +90 degrees about Z at the shoulder turns the hanging arm to +X.
        CFrame shoulder;
        shoulder.pos = {1.5f, 4.5f, 0};
        CFrame quarter;
        quarter.rot = {0, -1, 0, 1, 0, 0, 0, 0, 1};
        const CFrame raise = geometry::multiply(geometry::multiply(shoulder, quarter), geometry::inverse(shoulder));
        for (const char* name : {"RightUpperArm", "RightLowerArm", "RightHand"}) {
            Instance* p = rig->find_first_child(name);
            CHECK(p != nullptr);
            if (p)
                p->set("CFrame", geometry::multiply(raise, std::get<CFrame>(p->get("CFrame", Access::Engine))),
                       Access::Engine);
        }
        const EditorCamera saved = camera;
        camera.look_at({0, 4, 10}, {0, 3.5f, 0});
        rgba = draw(*ws3);
        if (const char* out = std::getenv("GOBLOCKS_RIG_OUT")) {
            if (FILE* f = std::fopen(out, "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", kWidth, kHeight);
                for (int i = 0; i < kWidth * kHeight; ++i) std::fwrite(&rgba[size_t(i) * 4], 1, 3, f);
                std::fclose(f);
            }
        }
        const Mat4 rig_vp = camera.projection(float(kWidth) / kHeight) * camera.view();
        auto rig_at = [&](Vec3 world) {
            const Vec3 ndc = transform_point(rig_vp, world);
            const int x = int((ndc.x * 0.5f + 0.5f) * kWidth), y = int((0.5f - ndc.y * 0.5f) * kHeight);
            const unsigned char* p = &rgba[(size_t(y) * kWidth + x) * 4];
            return Pixel{p[0], p[1], p[2]};
        };
        // The rig faces -Z, so the camera at +Z sees its back.
        const Pixel shirt = rig_at({0, 4.15f, 0.55f});  // back of the upper torso
        std::fprintf(stderr, "rig shirt %d %d %d\n", shirt.r, shirt.g, shirt.b);
        CHECK(shirt.g > shirt.r + 30 && shirt.b > shirt.r + 30);
        const Pixel raised = rig_at({3.7f, 4.5f, 0.4f});  // the raised hand
        std::fprintf(stderr, "raised hand %d %d %d\n", raised.r, raised.g, raised.b);
        CHECK(raised.r > 110 && raised.r > raised.b + 30);
        const Pixel empty = rig_at({1.5f, 2.3f, 0.4f});  // where the hand hung at rest
        std::fprintf(stderr, "where the hand was %d %d %d\n", empty.r, empty.g, empty.b);
        CHECK(std::abs(empty.r - empty.b) < 25);
        camera = saved;
    }

    // The on-screen interface over the 3D view: a frame in its colour, and
    // a child that its ClipsDescendants parent cuts off at its edge.
    {
        auto starter = Instance::create("Folder", Access::Engine);
        auto sg = Instance::create("ScreenGui", Access::Engine);
        sg->set_parent(starter.get());
        auto box = Instance::create("Frame", Access::Engine);
        box->set("Position", UDim2{{0, 40}, {0, 40}}, Access::Engine);
        box->set("Size", UDim2{{0, 100}, {0, 80}}, Access::Engine);
        box->set("BackgroundColor3", Color3{1, 0, 1}, Access::Engine);
        box->set("ClipsDescendants", true, Access::Engine);
        box->set_parent(sg.get());
        auto child = Instance::create("Frame", Access::Engine);
        child->set("Position", UDim2{{0, 60}, {0, 10}}, Access::Engine);
        child->set("Size", UDim2{{0, 100}, {0, 20}}, Access::Engine);
        child->set("BackgroundColor3", Color3{0, 1, 0}, Access::Engine);
        child->set("BorderSizePixel", int64_t(0), Access::Engine);
        child->set_parent(box.get());
        // A label: dark letters on white, drawn from the glyph atlas.
        auto label = Instance::create("TextLabel", Access::Engine);
        label->set("Position", UDim2{{0, 160}, {0, 20}}, Access::Engine);
        label->set("Size", UDim2{{0, 140}, {0, 40}}, Access::Engine);
        label->set("BackgroundColor3", Color3{1, 1, 1}, Access::Engine);
        label->set("Text", std::string("GoBlocks"), Access::Engine);
        label->set("TextSize", 24.0, Access::Engine);
        label->set("TextColor3", Color3{0, 0, 0}, Access::Engine);
        label->set_parent(sg.get());
        // An image: a 2 x 2 orange picture stretched over 40 x 40.
        const std::string picture = (std::filesystem::temp_directory_path() / "goblocks_render_image.ppm").string();
        if (FILE* f = std::fopen(picture.c_str(), "wb")) {
            std::fprintf(f, "P6\n2 2\n255\n");
            for (int i = 0; i < 4; ++i) std::fwrite("\xff\x80\x00", 1, 3, f);
            std::fclose(f);
        }
        auto image = Instance::create("ImageLabel", Access::Engine);
        image->set("Position", UDim2{{0, 40}, {0, 140}}, Access::Engine);
        image->set("Size", UDim2{{0, 40}, {0, 40}}, Access::Engine);
        image->set("BackgroundTransparency", 1.0, Access::Engine);
        image->set("Image", picture, Access::Engine);
        image->set_parent(sg.get());
        // Rounded into a circle by a UICorner: the corners of its box stay empty.
        auto round = Instance::create("UICorner", Access::Engine);
        round->set("CornerRadius", UDim{0.5f, 0}, Access::Engine);
        round->set_parent(image.get());
        // A white frame under a UIGradient: red to blue, fading out over
        // its right half.
        auto fade = Instance::create("Frame", Access::Engine);
        fade->set("Position", UDim2{{0, 100}, {0, 140}}, Access::Engine);
        fade->set("Size", UDim2{{0, 100}, {0, 40}}, Access::Engine);
        fade->set("BackgroundColor3", Color3{1, 1, 1}, Access::Engine);
        fade->set("BorderSizePixel", int64_t(0), Access::Engine);
        fade->set_parent(sg.get());
        auto tint = Instance::create("UIGradient", Access::Engine);
        tint->set("Color", ColorSequence{{{0, Color3{1, 0, 0}}, {1, Color3{0, 0, 1}}}}, Access::Engine);
        tint->set("Transparency", NumberSequence{{{0, 0, 0}, {0.5f, 1, 0}, {1, 1, 0}}}, Access::Engine);
        tint->set_parent(fade.get());
        // Half-size GUI pixels: every GUI pixel covers two output pixels.
        gui::TextEngine text;
        text.set_raster_scale(2);
        gui::ImageCache images;
        const gui::GuiDrawList list =
            gui::build_gui(*starter, {kWidth / 2.0f, kHeight / 2.0f}, &text, &images);
        // frame and border, child, label and border, 8 letters, the image, the gradient frame
        CHECK(list.quads.size() == 6 + 5 + 8 + 1 + 1);
        gui_override = &list;
        gui_atlas_override = &text.atlas();
        gui_images_override = &images;
        rgba = draw(*ws);
        gui_override = nullptr;
        gui_atlas_override = nullptr;
        gui_images_override = nullptr;
        const Pixel magenta = pixel(2 * 50, 2 * 70);
        std::fprintf(stderr, "gui frame %d %d %d\n", magenta.r, magenta.g, magenta.b);
        CHECK(magenta.r > 220 && magenta.b > 220 && magenta.g < 40);
        const Pixel inside = pixel(2 * 120, 2 * 60);  // the child, inside its parent
        std::fprintf(stderr, "gui child %d %d %d\n", inside.r, inside.g, inside.b);
        CHECK(inside.g > 220 && inside.r < 40);
        const Pixel cut = pixel(2 * 150, 2 * 60);  // where the child would reach past its parent
        std::fprintf(stderr, "gui clipped %d %d %d\n", cut.r, cut.g, cut.b);
        CHECK(!(cut.g > 220 && cut.r < 40));
        // Inside the label: some pixels are dark (letters), most are white.
        int dark = 0, white = 0;
        for (int y = 2 * 20; y < 2 * 60; ++y)
            for (int x = 2 * 160; x < 2 * 300; ++x) {
                const Pixel q = pixel(x, y);
                dark += q.r < 60 && q.g < 60 && q.b < 60;
                white += q.r > 240 && q.g > 240 && q.b > 240;
            }
        std::fprintf(stderr, "gui label: %d dark, %d white pixels\n", dark, white);
        CHECK(dark > 300 && white > dark);
        const Pixel orange = pixel(2 * 60, 2 * 160);
        std::fprintf(stderr, "gui image %d %d %d\n", orange.r, orange.g, orange.b);
        CHECK(orange.r > 240 && orange.g > 100 && orange.g < 160 && orange.b < 30);
        const Pixel corner = pixel(2 * 42, 2 * 142);
        std::fprintf(stderr, "gui rounded corner %d %d %d\n", corner.r, corner.g, corner.b);
        CHECK(!(corner.r > 240 && corner.g > 100 && corner.g < 160 && corner.b < 30));
        const Pixel reddish = pixel(2 * 102, 2 * 160);  // left edge: red, opaque
        std::fprintf(stderr, "gui gradient left %d %d %d\n", reddish.r, reddish.g, reddish.b);
        CHECK(reddish.r > 220 && reddish.g < 40 && reddish.b < 40);
        const Pixel quarter = pixel(2 * 125, 2 * 160);  // a quarter along: 3/4 red, 1/4 blue, half see-through
        std::fprintf(stderr, "gui gradient quarter %d %d %d\n", quarter.r, quarter.g, quarter.b);
        CHECK(quarter.r > quarter.b && quarter.r < 220);
        const Pixel faded = pixel(2 * 190, 2 * 160);  // right: fully see-through, so not the gradient's blue
        std::fprintf(stderr, "gui gradient right %d %d %d\n", faded.r, faded.g, faded.b);
        CHECK(!(faded.b > 200 && faded.r < 40 && faded.g < 40));
        if (const char* out = std::getenv("GOBLOCKS_GUI_OUT")) {
            if (FILE* f = std::fopen(out, "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", kWidth, kHeight);
                for (int i = 0; i < kWidth * kHeight; ++i) std::fwrite(&rgba[size_t(i) * 4], 1, 3, f);
                std::fclose(f);
            }
        }
    }

    // World interfaces: a SurfaceGui on the red block's Back face (the side
    // the camera sees), a billboard over the ball, and one hidden inside
    // the red block until it is AlwaysOnTop.
    {
        auto green_face = Instance::create("SurfaceGui", Access::Engine);
        green_face->set("Face", EnumValue{"NormalId", 2}, Access::Engine);
        green_face->set_parent(red);
        auto fill = Instance::create("Frame", Access::Engine);
        fill->set("Size", UDim2{{1, 0}, {1, 0}}, Access::Engine);
        fill->set("BackgroundColor3", Color3{0, 1, 0}, Access::Engine);
        fill->set_parent(green_face.get());
        auto sign = Instance::create("BillboardGui", Access::Engine);
        sign->set("Size", UDim2{{0, 40}, {0, 30}}, Access::Engine);
        sign->set("StudsOffset", Vector3{0, 5, 0}, Access::Engine);
        sign->set_parent(ball);
        auto cyan = Instance::create("Frame", Access::Engine);
        cyan->set("Size", UDim2{{1, 0}, {1, 0}}, Access::Engine);
        cyan->set("BackgroundColor3", Color3{0, 1, 1}, Access::Engine);
        cyan->set_parent(sign.get());
        auto hidden = Instance::create("BillboardGui", Access::Engine);
        hidden->set("Size", UDim2{{0, 10}, {0, 10}}, Access::Engine);
        hidden->set_parent(red);
        auto white = Instance::create("Frame", Access::Engine);
        white->set("Size", UDim2{{1, 0}, {1, 0}}, Access::Engine);
        white->set("BackgroundColor3", Color3{1, 1, 1}, Access::Engine);
        white->set_parent(hidden.get());

        gui::WorldView view;
        const Vec3 e = camera.position(), r = camera.right_vector(), u = camera.up_vector(), l = camera.look_vector();
        view.eye = {e.x, e.y, e.z};
        view.right = {r.x, r.y, r.z};
        view.up = {u.x, u.y, u.z};
        view.back = {-l.x, -l.y, -l.z};
        view.pixels_per_stud = kHeight / 2.0f / (2 * std::tan(camera.fov_y_degrees * 3.14159265f / 360));
        std::vector<gui::WorldGui> world = gui::build_world_gui({ws}, view);
        CHECK(world.size() == 3);
        world_gui_override = &world;
        rgba = draw(*ws);
        const Pixel face = at({-10, 2, 2.05f});
        std::fprintf(stderr, "surface gui %d %d %d\n", face.r, face.g, face.b);
        CHECK(face.g > 150 && face.r < 60);
        const Pixel above = at({10, 7, 0});
        std::fprintf(stderr, "billboard %d %d %d\n", above.r, above.g, above.b);
        CHECK(above.g > 220 && above.b > 220 && above.r < 40);
        const Pixel behind = at({-10, 2, 0});
        std::fprintf(stderr, "billboard behind a part %d %d %d\n", behind.r, behind.g, behind.b);
        CHECK(!(behind.r > 240 && behind.g > 240 && behind.b > 240));
        hidden->set("AlwaysOnTop", true, Access::Engine);
        world = gui::build_world_gui({ws}, view);
        rgba = draw(*ws);
        const Pixel on_top = at({-10, 2, 0});
        std::fprintf(stderr, "billboard on top %d %d %d\n", on_top.r, on_top.g, on_top.b);
        CHECK(on_top.r > 240 && on_top.g > 240 && on_top.b > 240);
        world_gui_override = nullptr;
        if (const char* out = std::getenv("GOBLOCKS_WORLD_GUI_OUT")) {
            if (FILE* f = std::fopen(out, "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", kWidth, kHeight);
                for (int i = 0; i < kWidth * kHeight; ++i) std::fwrite(&rgba[size_t(i) * 4], 1, 3, f);
                std::fclose(f);
            }
        }
    }

    // A particle: one green quad 10 studs in front of the camera, facing it.
    {
        const Vec3 p{0, 14, 20};
        const Vec3 r = camera.right_vector() * 3, u = camera.up_vector() * 3;
        const std::vector<ParticleQuad> quads{
            {{p.x, p.y, p.z}, 0, {r.x, r.y, r.z}, 0, {u.x, u.y, u.z}, 0, {0, 1, 0, 1}}};
        particles_override = &quads;
        rgba = draw(*ws);
        particles_override = nullptr;
        const Pixel g = at(p);
        std::fprintf(stderr, "particle %d %d %d\n", g.r, g.g, g.b);
        CHECK(g.g > 200 && g.r < 60 && g.b < 60);
    }

    renderer.release();
    SDL_DestroyGPUDevice(device);
    SDL_Quit();
    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
