// The default camera that follows a character: orbits around the subject,
// turned by right-drag and zoomed by the wheel, as the default Roblox camera
// does. Plain maths with no window code; the editor's viewport feeds it the
// mouse each frame and copies the result to the camera (the same split as
// render::EditorCamera).
#pragma once

#include "../core/value.hpp"

namespace goblocks::characters {

struct FollowCameraInput {
    float look_dx = 0, look_dy = 0;  // pixels dragged with the right button
    float zoom = 0;                  // wheel notches, positive = in
};

class FollowCamera {
public:
    float distance = 12.5f;  // studs behind the subject
    float min_distance = 0.5f, max_distance = 128;  // Player.CameraMin/MaxZoomDistance
    float look_speed = 0.005f;  // radians per pixel
    // Turns the camera to look the way a character faces, once, when it
    // starts following.
    void face(float yaw) { yaw_ = yaw; }

    void update(const FollowCameraInput& in);

    // Where the camera is and what it looks at, for a subject whose head
    // (the point looked at) is at `focus`.
    Vector3 position(Vector3 focus) const;
    float yaw() const { return yaw_; }

private:
    float yaw_ = 0;    // radians; the camera sits at +sin, +cos behind the focus
    float pitch_ = 0.2f;  // radians, positive looks down on the subject
};

}  // namespace goblocks::characters
