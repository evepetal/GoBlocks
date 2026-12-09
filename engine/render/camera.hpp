// The editor's viewport camera: a free-flying camera driven like Studio's.
//
//   W A S D      move forward, left, back, right    Q / E  down / up
//   Shift        move slower, for fine positioning
//   right drag   look around                        middle drag  pan
//   wheel        zoom toward the mouse pointer      F  focus on the selection
//   , and .      turn left / right; after F, orbit around the focused point
//
// The camera is plain maths with no window or GPU code: the viewport turns
// input into a CameraInput each frame and calls update(). Positions are in
// studs, Y is up, and the camera looks down its own -Z (Roblox's
// LookVector), so its CFrame can be written to the place's Camera object.
#pragma once

#include <array>

#include "render_math.hpp"

namespace goblocks::render {

struct CameraInput {
    bool forward = false, back = false, left = false, right = false, up = false, down = false;
    bool slow = false;                    // Shift held
    float look_dx = 0, look_dy = 0;       // pixels dragged with the right button
    float pan_dx = 0, pan_dy = 0;         // pixels dragged with the middle button
    float zoom = 0;                       // wheel notches, positive = in
    Vec3 zoom_direction{};                // unit ray through the pointer; zero = straight ahead
    int turn = 0;                         // -1 for ",", +1 for "."
    float dt = 0;                         // seconds since the last frame
    float viewport_height = 1;            // pixels, scales panning to the view
};

struct Ray {
    Vec3 origin, direction;  // direction is unit length
};

class EditorCamera {
public:
    // Studio's defaults: 70 degree vertical field of view.
    float fov_y_degrees = 70;
    float near_z = 0.5f, far_z = 10000;  // Studio's near plane is 0.5 studs too
    float move_speed = 32;     // studs per second
    float look_speed = 0.005f; // radians per pixel

    EditorCamera();

    void update(const CameraInput& in);

    // Points the camera at a box of the given centre and radius, from the
    // current viewing direction, and orbits around it afterwards.
    void focus_on(Vec3 centre, float radius);

    // Places the camera at position, looking at target.
    void look_at(Vec3 position, Vec3 target);

    Vec3 position() const { return position_; }
    Vec3 focus() const { return focus_; }
    float yaw() const { return yaw_; }
    float pitch() const { return pitch_; }
    Vec3 look_vector() const;
    Vec3 right_vector() const;
    Vec3 up_vector() const;

    Mat4 view() const;
    Mat4 projection(float aspect) const;

    // The ray from the camera through a point of the view, given in
    // normalised device coordinates (-1..1, +Y up).
    Ray ray(float ndc_x, float ndc_y, float aspect) const;

    // The camera as a Roblox CFrame: position plus a row-major 3x3 rotation
    // whose columns are the right, up and back axes.
    std::array<float, 9> rotation_rows() const;

private:
    Vec3 position_{};
    Vec3 focus_{};
    float yaw_ = 0;    // radians, 0 looks toward -Z, positive turns left
    float pitch_ = 0;  // radians, positive looks up
};

}  // namespace goblocks::render
