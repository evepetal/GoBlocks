// Checks the Move, Scale and Rotate tools without a window: the maths,
// which parts a selection moves, handle layout and hit testing, each kind
// of drag with snapping and modifiers, and that a whole drag through the
// controller is exactly one undo step.
#include "check.hpp"
#include "editor/tools/tool_controller.hpp"
#include "engine/core/instance.hpp"

using namespace goblocks;
using namespace goblocks::tools;
using render::EditorCamera;
using render::kPi;

namespace {

Instance* add(const char* cls, Instance* parent) {
    auto i = Instance::create(cls, Access::Engine);
    i->set_parent(parent);
    return i.get();
}

void place(Instance* p, float x, float y, float z) {
    CFrame cf;
    cf.pos = {x, y, z};
    p->set("CFrame", cf);
}

bool near(Vec3 a, Vec3 b, float eps = 1e-3f) {
    return std::fabs(a.x - b.x) <= eps && std::fabs(a.y - b.y) <= eps && std::fabs(a.z - b.z) <= eps;
}

// A ray through the screen point where `world` appears, as the pointer
// would make it.
Ray ray_at(const ViewInfo& view, Vec3 world) {
    Vec2 s;
    view.project(world, &s);
    return view.ray(s);
}

Vec2 screen_of(const ViewInfo& view, Vec3 world) {
    Vec2 s;
    view.project(world, &s);
    return s;
}

}  // namespace

int main() {
    // ---- Maths
    CHECK_NEAR(snap(2.4f, 1), 2, 1e-6);
    CHECK_NEAR(snap(-2.6f, 1), -3, 1e-6);
    CHECK_NEAR(snap(0.3f, 0.25f), 0.25f, 1e-6);
    CHECK_NEAR(snap(1.234f, 0), 1.234f, 1e-6);  // zero step: no snapping
    {
        CFrame cf;
        cf.pos = {5, 0, 0};
        const CFrame r = rotate_about(cf, Vec3{0, 0, 0}, Vec3{0, 1, 0}, kPi / 2);
        // A quarter turn about +Y takes +X to -Z.
        CHECK(near(to_vec(r.pos), Vec3{0, 0, -5}));
        CHECK(near(axis_of(r, 0), Vec3{0, 0, -1}));
        CHECK(near(axis_of(r, 1), Vec3{0, 1, 0}));
        CHECK(near(axis_of(r, 2), Vec3{1, 0, 0}));
    }
    {
        float t = 0;
        const Ray ray{Vec3{3, 10, 0}, Vec3{0, -1, 0}};
        CHECK(closest_on_line(ray, Vec3{0, 0, 0}, Vec3{1, 0, 0}, &t));
        CHECK_NEAR(t, 3, 1e-5);
        CHECK(!closest_on_line(ray, Vec3{0, 0, 0}, Vec3{0, 1, 0}, &t));  // parallel
        // About one degree off the axis still counts as parallel: the
        // answer would swing wildly with tiny pointer moves.
        const float one = kPi / 180;
        CHECK(!closest_on_line(Ray{Vec3{0, 10, 0}, Vec3{std::sin(one), -std::cos(one), 0}}, Vec3{}, Vec3{0, 1, 0}, &t));
    }

    auto game = Instance::create("DataModel", Access::Engine);
    Instance* ws = add("Workspace", game.get());
    Instance* part = add("Part", ws);
    part->set("Size", goblocks::Vector3{4, 2, 2});
    place(part, 0, 1, 0);

    // ---- Targets and the handle box
    Instance* model = add("Model", ws);
    Instance* a = add("Part", model);
    Instance* b = add("Part", model);
    Instance* script = add("Script", model);
    (void)script;
    a->set("Size", goblocks::Vector3{2, 2, 2});
    b->set("Size", goblocks::Vector3{2, 2, 2});
    place(a, 10, 1, 0);
    place(b, 14, 1, 0);
    {
        const auto t = collect_targets({model, a});  // a only once
        CHECK(t.size() == 2);
        CHECK(primary_part({model}, t) == a);  // no PrimaryPart: the first part
        model->set("PrimaryPart", InstanceRef{b});
        CHECK(primary_part({model}, t) == b);
        const TransformBox box = fit_box(t, CFrame{});
        CHECK(near(to_vec(box.frame.pos), Vec3{12, 1, 0}));
        CHECK(near(box.size, Vec3{6, 2, 2}));
        CHECK(collect_targets({script}).empty());
    }

    EditorCamera camera;
    camera.look_at(Vec3{8, 12, 24}, Vec3{0, 1, 0});
    ViewInfo view{&camera, 0, 0, 800, 600};

    // ---- Handles: layout and hit testing
    const TransformBox box{part_cframe(*part), part_size(*part)};
    {
        const auto move = layout_handles(HandleKind::Move, box, view);
        CHECK(move.size() == 6);
        for (const auto& s : move) CHECK(s.visible);
        // The +X arrow starts just past the +X face and points along +X.
        const HandleShape& px = move[0];
        CHECK(px.handle == (Handle{HandleKind::Move, 0, 1}));
        CHECK(px.base.x > 2 && px.tip.x > px.base.x);
        const Vec2 mid{(px.screen[0].x + px.screen[1].x) / 2, (px.screen[0].y + px.screen[1].y) / 2};
        CHECK(hit_test(move, mid) == (Handle{HandleKind::Move, 0, 1}));
        CHECK(hit_test(move, Vec2{5, 5}).kind == HandleKind::None);

        // Handles keep their size on screen: twice as far, twice as long.
        EditorCamera far_cam;
        far_cam.look_at(Vec3{16, 23, 48}, Vec3{0, 1, 0});
        const ViewInfo far_view{&far_cam, 0, 0, 800, 600};
        const auto far_move = layout_handles(HandleKind::Move, box, far_view);
        const float near_len = render::length(px.tip - px.base);
        const float far_len = render::length(far_move[0].tip - far_move[0].base);
        CHECK(far_len > near_len * 1.7f && far_len < near_len * 2.3f);

        const auto rings = layout_handles(HandleKind::Rotate, box, view);
        CHECK(rings.size() == 3);
        CHECK(rings[1].screen.size() > 8);
        CHECK(hit_test(rings, rings[1].screen[5]) == (Handle{HandleKind::Rotate, 1, 1}));

        // The Transform tool shows the rings and the arrows together, and
        // each is picked as what it is.
        const auto both = layout_handles(HandleKind::Transform, box, view);
        CHECK(both.size() == 9);
        CHECK(hit_test(both, move[0].screen[1]) == (Handle{HandleKind::Move, 0, 1}));
        CHECK(hit_test(both, rings[1].screen[5]) == (Handle{HandleKind::Rotate, 1, 1}));
        CHECK(layout_handles(HandleKind::Transform, box, ViewInfo{}).empty());  // no camera, nothing

        const auto balls = layout_handles(HandleKind::Scale, box, view);
        CHECK(hit_test(balls, balls[2].screen[1]) == (Handle{HandleKind::Scale, 1, 1}));

        Overlay ov;
        draw_handles(move, Handle{}, ov);
        CHECK(ov.triangles.size() == 6);
        draw_box(box, view, 0xffffffff, 1, ov);
        CHECK(ov.lines.size() == 6 + 12);
    }

    const SnapSettings snap1;  // 1 stud, 45 degrees
    const Vec3 X{1, 0, 0}, Y{0, 1, 0};

    // ---- Move: along X, snapped to whole studs
    {
        Drag d;
        CHECK(d.begin({HandleKind::Move, 0, 1}, box, {part}, part, ray_at(view, Vec3{3, 1, 0})));
        CHECK(d.update(ray_at(view, Vec3{7.3f, 1, 0}), snap1, {}));
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{4, 1, 0}));
        CHECK(d.describe() == "Move 4 studs");
        SnapSettings free = snap1;
        free.snap_move = false;
        d.update(ray_at(view, Vec3{7.3f, 1, 0}), free, {});
        CHECK_NEAR(part_cframe(*part).pos.x, 4.3f, 1e-3);
        d.restore();
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{0, 1, 0}));
        CHECK(!d.changed());
    }

    // ---- Free drag with a scene: the part lands on the surface under the pointer
    {
        Instance* platform = add("Part", ws);
        platform->set("Size", goblocks::Vector3{6, 2, 6});
        place(platform, 20, 3, 0);  // top face at y = 4
        const render::SceneParts scene = render::collect_parts(*ws);
        Drag d;
        CHECK(d.begin_free({part}, Vec3{0, 1, 0}, ray_at(view, Vec3{0, 1, 0}), &scene));
        CHECK(d.update(ray_at(view, Vec3{20, 4, 0}), snap1, {}));
        // Resting on the top face: centre 1 stud (half its height) above it.
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{20, 5, 0}));
        d.restore();
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{0, 1, 0}));
        // The part never lands on itself: with only the part in the scene the
        // drag falls back to the horizontal plane.
        platform->set_parent(nullptr);
        const render::SceneParts alone = render::collect_parts(*ws);
        CHECK(d.begin_free({part}, Vec3{0, 1, 0}, ray_at(view, Vec3{0, 1, 0}), &alone));
        CHECK(d.update(ray_at(view, Vec3{3, 1, 0}), snap1, {}));
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{3, 1, 0}));
        d.restore();
    }

    // ---- Free drag onto a wedge: the part rests on the slope, not on the
    // top of the wedge's box
    {
        Instance* ramp = add("WedgePart", ws);
        ramp->set("Size", goblocks::Vector3{6, 4, 8});
        place(ramp, 20, 2, 0);
        // The slope runs from the bottom front edge (z = -4, y = 0) up to
        // the top back edge (z = 4, y = 4): the plane y = 2 + z / 2, facing
        // up and forward along (0, 2, -1).
        const Vec3 slope_normal = render::normalize(Vec3{0, 2, -1});
        const Vec3 on_slope{20, 2, 0};
        const render::SceneParts scene = render::collect_parts(*ws);
        // How far the part's box is from the slope: its lowest corner's
        // height above the plane. 0 is resting on it, less is sunk in.
        auto gap = [&] {
            const Vec3 c = to_vec(part_cframe(*part).pos);
            const Vec3 size = part_size(*part);
            float lowest = 1e9f;
            for (int corner = 0; corner < 8; ++corner) {
                const Vec3 p = c + Vec3{(corner & 1 ? 0.5f : -0.5f) * size.x, (corner & 2 ? 0.5f : -0.5f) * size.y,
                                        (corner & 4 ? 0.5f : -0.5f) * size.z};
                lowest = std::min(lowest, render::dot(p - on_slope, slope_normal));
            }
            return lowest;
        };
        // Seen from in front of the ramp, where the slope faces the camera.
        EditorCamera front_camera;
        front_camera.look_at(Vec3{14, 14, -20}, Vec3{20, 2, 0});
        const ViewInfo front{&front_camera, 0, 0, 800, 600};
        Drag d;
        CHECK(d.begin_free({part}, Vec3{0, 1, 0}, ray_at(front, Vec3{0, 1, 0}), &scene));
        SnapSettings free = snap1;
        free.snap_move = false;
        CHECK(d.update(ray_at(front, Vec3{20.3f, 2.2f, 0.4f}), free, {}));
        CHECK_NEAR(gap(), 0, 1e-3);
        // The point that was grabbed (the part's centre) stays under the
        // pointer as near as the slope allows: straight out from the
        // pointed-at spot, so sideways it has not moved from it.
        CHECK_NEAR(part_cframe(*part).pos.x, 20.3f, 1e-3);
        // With the grid on, the part sits on whole studs across the slope
        // (x) and along the ground (z), and is still exactly on the slope.
        CHECK(d.update(ray_at(front, Vec3{20.3f, 2.2f, 0.4f}), snap1, {}));
        const Vec3 snapped = to_vec(part_cframe(*part).pos);
        CHECK_NEAR(snapped.x, 20, 1e-4);
        CHECK_NEAR(snapped.z, std::round(snapped.z), 1e-4);
        CHECK_NEAR(gap(), 0, 1e-3);
        d.restore();
        ramp->set_parent(nullptr);
    }

    // ---- Rotate: about Y, snapped to 45 degrees
    {
        Drag d;
        const Vec3 c{0, 1, 0};
        CHECK(d.begin({HandleKind::Rotate, 1, 1}, box, {part}, part, ray_at(view, c + X * 5)));
        d.update(ray_at(view, c + rotate_vector(X * 5, Y, 50 * kPi / 180)), snap1, {});
        CHECK(near(axis_of(part_cframe(*part), 0), rotate_vector(X, Y, kPi / 4)));
        CHECK(d.describe() == "Rotate 45\xC2\xB0");
        // Past half a turn in small steps keeps adding up.
        for (int deg = 60; deg <= 270; deg += 30)
            d.update(ray_at(view, c + rotate_vector(X * 5, Y, float(deg) * kPi / 180)), snap1, {});
        CHECK(d.describe() == "Rotate 270\xC2\xB0");
        d.restore();
    }

    // ---- Scale: +X face, then Ctrl (both sides), then Shift (all axes)
    {
        Drag d;
        CHECK(d.begin({HandleKind::Scale, 0, 1}, box, {part}, part, ray_at(view, Vec3{2, 1, 0})));
        d.update(ray_at(view, Vec3{4.4f, 1, 0}), snap1, {});
        CHECK(near(part_size(*part), Vec3{6, 2, 2}));
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{1, 1, 0}));  // the -X face stayed put
        d.update(ray_at(view, Vec3{4.4f, 1, 0}), snap1, {true, false});
        CHECK(near(part_size(*part), Vec3{8, 2, 2}));
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{0, 1, 0}));
        d.update(ray_at(view, Vec3{4, 1, 0}), snap1, {false, true});
        CHECK(near(part_size(*part), Vec3{6, 3, 3}));
        // Shrinking stops at one step.
        d.update(ray_at(view, Vec3{-20, 1, 0}), snap1, {});
        CHECK(near(part_size(*part), Vec3{1, 2, 2}));
        d.restore();
        CHECK(near(part_size(*part), Vec3{4, 2, 2}));
    }

    // ---- Round shapes stay round
    {
        Instance* ball = add("Part", ws);
        ball->set("Shape", EnumValue{"PartType", 0});
        ball->set("Size", goblocks::Vector3{2, 2, 2});
        place(ball, 0, 20, 0);
        const TransformBox bb{part_cframe(*ball), part_size(*ball)};
        Drag d;
        CHECK(d.begin({HandleKind::Scale, 0, 1}, bb, {ball}, ball, ray_at(view, Vec3{1, 20, 0})));
        d.update(ray_at(view, Vec3{3, 20, 0}), snap1, {});
        CHECK(near(part_size(*ball), Vec3{4, 4, 4}));

        Instance* cyl = add("Part", ws);
        cyl->set("Shape", EnumValue{"PartType", 2});
        cyl->set("Size", goblocks::Vector3{4, 2, 2});
        place(cyl, 0, 30, 0);
        const TransformBox cb{part_cframe(*cyl), part_size(*cyl)};
        Drag e;
        CHECK(e.begin({HandleKind::Scale, 1, 1}, cb, {cyl}, cyl, ray_at(view, Vec3{0, 31, 0})));
        e.update(ray_at(view, Vec3{0, 33, 0}), snap1, {});
        CHECK(near(part_size(*cyl), Vec3{4, 4, 4}));  // Y grew, Z followed, length kept
        ball->set_parent(nullptr);
        cyl->set_parent(nullptr);
    }

    // ---- The controller: one drag is one undo step
    History history(game);
    std::vector<Instance*> selection{part};
    const render::SceneParts scene = render::collect_parts(*ws);
    ToolController tools;
    auto frame = [&](HandleKind tool, Vec2 pos, bool pressed, bool down, bool released, bool cancel = false) {
        ToolFrame f;
        f.view = view;
        f.tool = tool;
        f.selection = &selection;
        f.scene = &scene;
        f.history = &history;
        f.click_target = [](const Instance* hit) { return const_cast<Instance*>(hit); };
        f.input.pos = pos;
        f.input.hovered = true;
        f.input.pressed = pressed;
        f.input.down = down;
        f.input.released = released;
        f.input.cancel = cancel;
        return tools.frame(f);
    };
    {
        const auto handles = layout_handles(HandleKind::Move, box, view);
        const Vec2 grip = handles[0].screen[1];  // +X arrow tip
        CHECK(frame(HandleKind::Move, grip, false, false, false).captured);  // hovering a handle
        CHECK(tools.hovered() == (Handle{HandleKind::Move, 0, 1}));
        CHECK(frame(HandleKind::Move, grip, true, true, false).captured);
        CHECK(tools.dragging());
        // Several frames of dragging...
        for (float x = 4; x <= 6; x += 0.5f) frame(HandleKind::Move, screen_of(view, handles[0].tip + X * x), false, true, false);
        // ...and an undo step appears only on release.
        CHECK(history.undo_steps().empty());
        const ToolResult r = frame(HandleKind::Move, screen_of(view, handles[0].tip + X * 6), false, false, true);
        CHECK(r.captured);
        CHECK(!tools.dragging());
        CHECK(history.undo_steps().size() == 1);
        CHECK(history.undo_steps().back().name == "Move");
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{6, 1, 0}));
        CHECK(history.undo());
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{0, 1, 0}));
    }
    {
        // The Transform tool drags with the Move arrows and the Rotate rings.
        const auto arrows = layout_handles(HandleKind::Move, box, view);
        const Vec2 grip = arrows[0].screen[1];
        frame(HandleKind::Transform, grip, true, true, false);
        CHECK(tools.dragging());
        frame(HandleKind::Transform, screen_of(view, arrows[0].tip + X * 2), false, true, false);
        frame(HandleKind::Transform, screen_of(view, arrows[0].tip + X * 2), false, false, true);
        CHECK(history.undo_steps().size() == 1 && history.undo_steps().back().name == "Move");
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{2, 1, 0}));
        CHECK(history.undo());

        const auto rings = layout_handles(HandleKind::Rotate, box, view);
        frame(HandleKind::Transform, rings[1].screen[5], true, true, false);
        CHECK(tools.dragging() && tools.hovered() == (Handle{HandleKind::Rotate, 1, 1}));
        frame(HandleKind::Transform, rings[1].screen[5], false, true, false, true);  // Escape
        CHECK(!tools.dragging() && history.undo_steps().empty());
    }
    {
        // Escape mid-drag puts the part back and leaves no step.
        const auto handles = layout_handles(HandleKind::Move, box, view);
        const Vec2 grip = handles[0].screen[1];
        frame(HandleKind::Move, grip, true, true, false);
        frame(HandleKind::Move, screen_of(view, handles[0].tip + X * 3), false, true, false);
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{3, 1, 0}));
        frame(HandleKind::Move, screen_of(view, handles[0].tip + X * 3), false, true, false, true);
        CHECK(!tools.dragging());
        CHECK(near(to_vec(part_cframe(*part).pos), Vec3{0, 1, 0}));
        CHECK(history.undo_steps().empty());
        // A press and release on a handle without moving leaves no step either.
        frame(HandleKind::Move, grip, true, true, false);
        frame(HandleKind::Move, grip, false, false, true);
        CHECK(history.undo_steps().empty());
    }
    {
        // Select tool: a click on a part is left to the viewport...
        const Vec2 on_a = screen_of(view, Vec3{10, 2, 0});
        CHECK(!frame(HandleKind::None, on_a, true, true, false).captured);
        CHECK(!frame(HandleKind::None, on_a, false, false, true).captured);
        // ...but pressing and dragging an unselected part selects and drags it.
        frame(HandleKind::None, on_a, true, true, false);
        const ToolResult r = frame(HandleKind::None, screen_of(view, Vec3{12.2f, 2, 0}), false, true, false);
        CHECK(r.captured);
        CHECK(r.select == a);
        CHECK(near(to_vec(part_cframe(*a).pos), Vec3{12, 1, 0}));
        CHECK(near(to_vec(part_cframe(*b).pos), Vec3{14, 1, 0}));  // b was not dragged
        frame(HandleKind::None, screen_of(view, Vec3{12.2f, 2, 0}), false, false, true);
        CHECK(history.undo_steps().size() == 1);
        CHECK(history.undo_steps().back().name == "Drag");
    }
    return failures;
}
