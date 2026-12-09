#include "follow_camera.hpp"

#include <algorithm>
#include <cmath>

namespace goblocks::characters {

void FollowCamera::update(const FollowCameraInput& in) {
    // Dragging right turns the view right, which moves the camera left.
    yaw_ -= in.look_dx * look_speed;
    // Dragging down looks further down on the subject. Straight up and down
    // are left alone: past 80 degrees the view flips.
    pitch_ = std::clamp(pitch_ + in.look_dy * look_speed, -1.4f, 1.4f);
    // Each notch closes a fifth of the distance (and opens it again), so the
    // steps feel even from near and far.
    distance = std::clamp(distance * std::pow(0.8f, in.zoom), min_distance, max_distance);
}

Vector3 FollowCamera::position(Vector3 focus) const {
    const float c = std::cos(pitch_);
    return {focus.x + std::sin(yaw_) * c * distance, focus.y + std::sin(pitch_) * distance,
            focus.z + std::cos(yaw_) * c * distance};
}

}  // namespace goblocks::characters
