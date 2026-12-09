// Checks the viewport camera's maths and Studio-style controls.
#include <cmath>
#include <cstdio>

#include "check.hpp"
#include "engine/render/camera.hpp"

using namespace goblocks::render;

// The projection the renderer used before depth was reversed (near plane at
// depth 0, far plane at 1), kept here so the test below shows what the
// reversal buys and would notice it being undone.
static Mat4 ordinary_depth_perspective(float fov_y, float aspect, float near_z, float far_z) {
    Mat4 p;
    const float f = 1.0f / std::tan(fov_y / 2);
    p.at(0, 0) = f / aspect;
    p.at(1, 1) = f;
    p.at(2, 2) = far_z / (near_z - far_z);
    p.at(2, 3) = near_z * far_z / (near_z - far_z);
    p.at(3, 2) = -1;
    p.at(3, 3) = 0;
    return p;
}

// Depth runs from 1 at the near plane to 0 at the far plane, and follows
// near * (far - d) / (d * (far - near)) in between (worked out by hand from
// the similar triangles, not from the matrix).
static void test_depth_is_reversed() {
    EditorCamera cam;
    cam.look_at({0, 0, 0}, {0, 0, -1});
    const Mat4 vp = cam.projection(16.0f / 9.0f) * cam.view();
    const double n = cam.near_z, f = cam.far_z;
    CHECK_NEAR(transform_point(vp, {0, 0, -cam.near_z}).z, 1, 1e-6);
    CHECK_NEAR(transform_point(vp, {0, 0, -cam.far_z}).z, 0, 1e-6);
    float last = 2;
    for (const double d : {0.5, 1.0, 2.0, 10.0, 100.0, 1000.0, 5000.0, 10000.0}) {
        const float depth = transform_point(vp, {3, -2, float(-d)}).z;  // off the axis: depth only follows distance along it
        CHECK_NEAR(depth, n * (f - d) / (d * (f - n)), 1e-6);
        CHECK(depth < last);  // farther is always less
        last = depth;
    }
    // Behind the near plane and beyond the far plane fall outside 0..1.
    CHECK(transform_point(vp, {0, 0, -0.25f}).z > 1);
    CHECK(transform_point(vp, {0, 0, -20000}).z < 0);
}

// The point of reversing depth: far surfaces that are close together must
// still come out in the right order. This works depth out the way the GPU
// does (a float matrix times a float position, then z / w, kept as a
// float) for two points 0.01 studs apart along the view, from cameras
// well away from the origin, where float positions are coarser.
static void test_depth_tells_far_surfaces_apart() {
    const float aspect = 16.0f / 9.0f;
    const Vec3 eyes[] = {{0, 10, 0}, {1500, 600, -900}, {-1999.5f, 123.25f, 1777.75f}, {700.3f, 1099.9f, 1900.1f}};
    const Vec3 looks[] = {{0, 0, -1}, {1, -0.2f, 0.3f}, {-0.6f, 0.1f, 0.8f}, {0.3f, -0.5f, -0.4f}};
    const float across[] = {0, 0.5f, -0.35f};  // where in the picture, as a share of the distance
    const float gap = 0.01f;
    for (const float d : {10.0f, 100.0f, 1000.0f, 5000.0f, 9000.0f}) {
        int told = 0, told_before = 0, tries = 0;
        for (const Vec3 eye : eyes)
            for (const Vec3 look : looks)
                for (const float side : across) {
                    EditorCamera cam;
                    cam.look_at(eye, eye + normalize(look) * 10);
                    const Vec3 front = cam.position() + cam.look_vector() * d + cam.right_vector() * (side * d) +
                                       cam.up_vector() * (side * 0.5f * d);
                    const Vec3 behind = front + cam.look_vector() * gap;
                    const Mat4 vp = cam.projection(aspect) * cam.view();
                    const Mat4 before = ordinary_depth_perspective(cam.fov_y_degrees * kPi / 180.0f, aspect,
                                                                   cam.near_z, cam.far_z) * cam.view();
                    ++tries;
                    if (transform_point(vp, front).z > transform_point(vp, behind).z) ++told;
                    if (transform_point(before, front).z < transform_point(before, behind).z) ++told_before;
                }
        CHECK(told == tries);  // reversed depth: every pair, at every distance
        // Ordinary depth could not: from 1,000 studs out a float near 1
        // moves in steps worth a stud or more of distance, so which of the
        // two came out in front was down to rounding. (It got a few right
        // by chance, so the check is only that it did not get them all.)
        if (d >= 1000) CHECK(told_before < tries);
        std::printf("depth at %5.0f studs, faces %.2f apart: reversed tells %d of %d apart, ordinary %d\n",
                    double(d), double(gap), told, tries, told_before);
    }
}

int main() {
    test_depth_is_reversed();
    test_depth_tells_far_surfaces_apart();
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
