// Checks the viewport camera's maths and Studio-style controls.
#include "check.hpp"
#include "engine/render/camera.hpp"

using namespace goblocks::render;

int main() {
    EditorCamera cam;
    cam.look_at({0, 10, 20}, {0, 0, 0});

    // The look target lands in the middle of the view, in front of the camera.
    const Mat4 vp = cam.projection(16.0f / 9.0f) * cam.view();
    const Vec3 centre = transform_point(vp, {0, 0, 0});
    CHECK_NEAR(centre.x, 0, 1e-5);
    CHECK_NEAR(centre.y, 0, 1e-5);
    CHECK(centre.z > 0 && centre.z < 1);  // inside the 0..1 depth range
    // Up in the world is up on screen; the camera's right is +X here.
    CHECK(transform_point(vp, {0, 1, 0}).y > 0);
    CHECK(transform_point(vp, {1, 0, 0}).x > 0);
    // Behind the camera is outside the depth range.
    const Mat4 view = cam.view();
    CHECK(transform_point(view, {0, 10, 30}).z > 0);  // view space looks down -Z

    // A ray through the centre of the view points where the camera looks.
    const Ray r = cam.ray(0, 0, 16.0f / 9.0f);
    CHECK_NEAR(dot(r.direction, normalize(Vec3{0, -10, -20})), 1, 1e-5);
    // A ray through the top edge goes up by half the field of view.
    const Ray top = cam.ray(0, 1, 1);
    CHECK_NEAR(std::acos(dot(top.direction, cam.look_vector())) * 180 / kPi, 35, 1e-3);

    // W moves along the look direction at move_speed; Shift is slower.
    CameraInput in;
    in.forward = true;
    in.dt = 0.5f;
    Vec3 before = cam.position();
    cam.update(in);
    CHECK_NEAR(length(cam.position() - before), cam.move_speed * 0.5f, 1e-3);
    in.slow = true;
    before = cam.position();
    cam.update(in);
    CHECK(length(cam.position() - before) < cam.move_speed * 0.5f * 0.5f);

    // E goes straight up, Q straight down.
    in = {};
    in.up = true;
    in.dt = 1;
    before = cam.position();
    cam.update(in);
    CHECK_NEAR(cam.position().y - before.y, cam.move_speed, 1e-3);
    CHECK_NEAR(cam.position().x, before.x, 1e-4);

    // Right-drag turns in place: position fixed, direction changes.
    in = {};
    in.look_dx = 100;
    before = cam.position();
    const float yaw = cam.yaw();
    cam.update(in);
    CHECK_NEAR(length(cam.position() - before), 0, 1e-5);
    CHECK(cam.yaw() < yaw);  // dragging right turns right
    // Pitch stops short of straight down.
    in = {};
    in.look_dy = 1e6f;
    cam.update(in);
    CHECK(cam.pitch() > -kPi / 2 && cam.look_vector().y < -0.99f);

    // Focus (F) puts the target in the middle and the whole sphere in view.
    cam.look_at({0, 10, 20}, {0, 0, 0});
    cam.focus_on({5, 5, 5}, 3);
    const Vec3 f = transform_point(cam.projection(1) * cam.view(), {5, 5, 5});
    CHECK_NEAR(f.x, 0, 1e-4);
    CHECK_NEAR(f.y, 0, 1e-4);
    CHECK_NEAR(length(cam.focus() - Vec3{5, 5, 5}), 0, 1e-5);

    // "." orbits the focus: distance to it is kept, and it stays centred.
    const float d = length(cam.position() - cam.focus());
    in = {};
    in.turn = 1;
    cam.update(in);
    CHECK_NEAR(length(cam.position() - cam.focus()), d, 1e-3);
    CHECK_NEAR(dot(cam.look_vector(), normalize(cam.focus() - cam.position())), 1, 1e-4);

    // Wheel zooms toward the focus; panning moves sideways only.
    before = cam.position();
    in = {};
    in.zoom = 1;
    cam.update(in);
    CHECK(length(cam.position() - cam.focus()) < d);
    in = {};
    in.pan_dx = 50;
    in.viewport_height = 600;
    before = cam.position();
    const Vec3 look = cam.look_vector();
    cam.update(in);
    CHECK(length(cam.position() - before) > 0);
    CHECK_NEAR(dot(cam.position() - before, look), 0, 1e-4);

    // The CFrame written to the place's Camera: columns are right, up, back.
    const auto rot = cam.rotation_rows();
    const Vec3 back{rot[2], rot[5], rot[8]};
    CHECK_NEAR(dot(back, cam.look_vector()), -1, 1e-5);

    if (failures) std::fprintf(stderr, "%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
