// Checks ParticleEmitter particles without a GPU: how many spawn, how they
// move and age, where on the shape they start, how sequences are read, and
// that the render scene reads emitters out of the place.
#include <cmath>

#include "check.hpp"
#include "engine/core/instance.hpp"
#include "engine/render/particles.hpp"
#include "engine/render/render_scene.hpp"

using namespace goblocks;
using namespace goblocks::render;

namespace {

// Any address works as an emitter's identity; the system never reads it.
const Instance* const kA = reinterpret_cast<const Instance*>(0x10);

EmitterDraw emitter() {
    EmitterDraw e;
    e.source = kA;
    e.position = {0, 10, 0};
    e.half_size = {2, 0.5f, 1};
    e.lifetime = {1, 1};
    e.speed = {0, 0};
    return e;
}

void test_sequences() {
    NumberSequence q{{{0, 0, 0}, {0.5f, 10, 2}, {1, 0, 0}}};
    CHECK_NEAR(sample(q, 0), 0, 1e-6);
    CHECK_NEAR(sample(q, 0.25f), 5, 1e-5);
    CHECK_NEAR(sample(q, 0.5f), 10, 1e-5);
    CHECK_NEAR(sample(q, 0.5f, 1), 12, 1e-5);   // the envelope at its widest
    CHECK_NEAR(sample(q, 0.75f, -1), 4, 1e-5);  // halfway down: value 5, envelope 1
    CHECK_NEAR(sample(q, 1), 0, 1e-6);
    ColorSequence c{{{0, {1, 0, 0}}, {1, {0, 0, 1}}}};
    Vec3 mid = sample(c, 0.5f);
    CHECK_NEAR(mid.x, 0.5, 1e-6);
    CHECK_NEAR(mid.z, 0.5, 1e-6);
}

void test_rate_and_lifetime() {
    ParticleSystem ps;
    EmitterDraw e = emitter();
    e.rate = 20;
    std::vector<EmitterDraw> list{e};
    // 0.5 s at 20 a second, in uneven steps: the fractions carry over.
    for (int i = 0; i < 7; ++i) ps.step(0.5f / 7, list);
    CHECK(ps.count(kA) == 10 || ps.count(kA) == 9);  // float rounding may owe the last one
    // All live for exactly 1 s, so after 1 more second only the newest
    // second's worth remain.
    for (int i = 0; i < 10; ++i) ps.step(0.1f, list);
    CHECK(ps.count(kA) >= 19 && ps.count(kA) <= 21);
    // Disabled: no new ones, and the old ones die out.
    list[0].enabled = false;
    ps.step(1.01f, list);
    CHECK(ps.count(kA) == 0);
    // TimeScale 0 freezes everything.
    list[0].enabled = true;
    list[0].time_scale = 0;
    ps.step(1, list);
    CHECK(ps.count(kA) == 0);
}

void test_emit_clear_and_removal() {
    ParticleSystem ps;
    EmitterDraw e = emitter();
    e.rate = 0;
    std::vector<EmitterDraw> list{e};
    ps.emit(kA, 16);
    ps.step(0.01f, list);
    CHECK(ps.count(kA) == 16);
    ps.emit(kA, 100000);  // capped
    ps.step(0.01f, list);
    CHECK(ps.count(kA) == ParticleSystem::kMaxParticlesPerEmitter);
    ps.clear(kA);
    CHECK(ps.count(kA) == 0);
    ps.emit(kA, 5);
    ps.step(0.01f, list);
    CHECK(ps.count(kA) == 5);
    ps.step(0.01f, {});  // the emitter left the place
    CHECK(ps.count() == 0);
}

void test_motion() {
    ParticleSystem ps;
    EmitterDraw e = emitter();
    e.rate = 0;
    e.half_size = {};
    e.lifetime = {10, 10};
    e.speed = {4, 4};
    e.emission_direction = 0;  // Right: +X
    std::vector<EmitterDraw> list{e};
    ps.emit(kA, 1);
    ps.step(0, list);
    for (int i = 0; i < 100; ++i) ps.step(0.01f, list);
    auto p = ps.positions(kA);
    CHECK(p.size() == 1);
    if (p.size() == 1) {
        CHECK_NEAR(p[0].x, 4, 1e-3);  // 4 studs a second for 1 s
        CHECK_NEAR(p[0].y, 10, 1e-4);
    }

    // Acceleration: s = a t^2 / 2 (to within the step size).
    ParticleSystem fall;
    list[0].speed = {0, 0};
    list[0].acceleration = {0, -10, 0};
    fall.emit(kA, 1);
    fall.step(0, list);
    for (int i = 0; i < 1000; ++i) fall.step(0.001f, list);
    p = fall.positions(kA);
    if (p.size() == 1) CHECK_NEAR(p[0].y, 10 - 5, 0.01);

    // Drag 1 halves the speed every second: 4 studs/s gives
    // 4 * (1 - 2^-1) / ln 2 = 2.885 studs in the first second.
    ParticleSystem drag;
    list[0].acceleration = {};
    list[0].speed = {4, 4};
    list[0].drag = 1;
    drag.emit(kA, 1);
    drag.step(0, list);
    for (int i = 0; i < 1000; ++i) drag.step(0.001f, list);
    p = drag.positions(kA);
    if (p.size() == 1) CHECK_NEAR(p[0].x, 4 * 0.5 / std::log(2.0), 0.01);

    // LockedToPart: particles move with the part.
    ParticleSystem locked;
    list[0].drag = 0;
    list[0].speed = {0, 0};
    list[0].locked_to_part = true;
    locked.emit(kA, 1);
    locked.step(0, list);
    list[0].position = {100, 10, 0};
    locked.step(0.01f, list);
    p = locked.positions(kA);
    if (p.size() == 1) CHECK_NEAR(p[0].x, 100, 1e-4);
}

void test_shapes() {
    for (int shape = 0; shape < 4; ++shape)
        for (int style = 0; style < 2; ++style) {
            ParticleSystem ps(uint32_t(shape * 2 + style + 7));
            EmitterDraw e = emitter();
            e.rate = 0;
            e.shape = shape;
            e.shape_style = style;
            ps.emit(kA, 500);
            ps.step(0, {e});
            for (Vec3 p : ps.positions(kA)) {
                const Vec3 d = p - e.position;
                // Every shape stays inside the part's box.
                CHECK(std::fabs(d.x) <= 2 + 1e-4f && std::fabs(d.y) <= 0.5f + 1e-4f && std::fabs(d.z) <= 1 + 1e-4f);
                if (shape == 0 && style == 1) {  // a box's surface: on one face
                    const bool on_face = std::fabs(std::fabs(d.x) - 2) < 1e-4f ||
                                         std::fabs(std::fabs(d.y) - 0.5f) < 1e-4f ||
                                         std::fabs(std::fabs(d.z) - 1) < 1e-4f;
                    CHECK(on_face);
                }
                if (shape == 3) CHECK_NEAR(d.y, 0, 1e-5);  // a disc is flat
            }
        }
}

void test_quads() {
    ParticleSystem ps;
    EmitterDraw e = emitter();
    e.rate = 0;
    e.half_size = {};
    e.size = {{{0, 2, 0}, {1, 2, 0}}};
    e.transparency = {{{0, 0.5f, 0}, {1, 0.5f, 0}}};
    e.color = {{{0, {1, 0, 0}}, {1, {1, 0, 0}}}};
    e.light_emission = 1;
    ps.emit(kA, 3);
    ps.step(0, {e});
    std::vector<ParticleQuad> q;
    ps.quads({{0, 10, 20}, {1, 0, 0}, {0, 1, 0}}, &q);
    CHECK(q.size() == 3);
    if (!q.empty()) {
        CHECK_NEAR(q[0].right[0], 1, 1e-5);  // half of Size 2, facing the camera
        CHECK_NEAR(q[0].up[1], 1, 1e-5);
        CHECK_NEAR(q[0].color[0], 0.5, 1e-5);  // red, premultiplied by alpha 0.5
        CHECK_NEAR(q[0].color[3], 0.5, 1e-5);
        CHECK_NEAR(q[0].glow, 1, 1e-6);
    }
    // Fully transparent particles are left out.
    ParticleSystem clear_ps;
    e.transparency = {{{0, 1, 0}, {1, 1, 0}}};
    clear_ps.emit(kA, 3);
    clear_ps.step(0, {e});
    clear_ps.quads({{0, 10, 20}, {1, 0, 0}, {0, 1, 0}}, &q);
    CHECK(q.empty());
}

void test_render_scene_reads_emitters() {
    auto ws = Instance::create("Workspace", Access::Engine);
    auto part = Instance::create("Part", Access::Engine);
    CFrame cf;
    cf.pos = {1, 2, 3};
    part->set("CFrame", cf);
    part->set("Size", goblocks::Vector3{4, 2, 6});
    part->set_parent(ws.get());
    auto pe = Instance::create("ParticleEmitter", Access::Engine);
    pe->set("Rate", 7.0);
    pe->set("Speed", NumberRange{2, 3});
    pe->set_parent(part.get());

    RenderScene scene;
    scene.attach(ws.get());
    scene.update();
    CHECK(scene.emitters().size() == 1);
    if (scene.emitters().size() == 1) {
        const EmitterDraw& d = scene.emitters()[0];
        CHECK(d.source == pe.get());
        CHECK_NEAR(d.rate, 7, 1e-6);
        CHECK_NEAR(d.speed.max, 3, 1e-6);
        CHECK_NEAR(d.position.z, 3, 1e-6);
        CHECK_NEAR(d.half_size.z, 3, 1e-6);
        CHECK_NEAR(d.lifetime.min, 5, 1e-6);  // the default
    }
    // Under an attachment, it emits from the attachment's world point.
    auto att = Instance::create("Attachment", Access::Engine);
    CFrame offset;
    offset.pos = {0, 1, 0};
    att->set("CFrame", offset);
    att->set_parent(part.get());
    pe->set_parent(att.get());
    scene.update();
    CHECK(scene.emitters().size() == 1);
    if (scene.emitters().size() == 1) {
        CHECK_NEAR(scene.emitters()[0].position.y, 3, 1e-6);
        CHECK_NEAR(scene.emitters()[0].half_size.x, 0, 1e-6);
    }
    pe->set_parent(nullptr);
    scene.update();
    CHECK(scene.emitters().empty());
}

}  // namespace

int main() {
    test_sequences();
    test_rate_and_lifetime();
    test_emit_clear_and_removal();
    test_motion();
    test_shapes();
    test_quads();
    test_render_scene_reads_emitters();
    if (failures) std::fprintf(stderr, "%d check(s) failed\n", failures);
    return failures ? 1 : 0;
}
