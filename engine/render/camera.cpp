// Viewport camera movement. See camera.hpp for the controls.
#include "camera.hpp"

#include <algorithm>

namespace goblocks::render {

namespace {
// Stop just short of straight up or down, where yaw stops meaning anything.
constexpr float kMaxPitch = 89.0f * kPi / 180.0f;
}  // namespace

EditorCamera::EditorCamera() {
    // A new place opens looking down at the spawn pad from behind and above.
    look_at(Vec3{0, 20, 32}, Vec3{0, 0, 0});
}

Vec3 EditorCamera::look_vector() const {
    return {-std::sin(yaw_) * std::cos(pitch_), std::sin(pitch_), -std::cos(yaw_) * std::cos(pitch_)};
}
Vec3 EditorCamera::right_vector() const { return {std::cos(yaw_), 0, -std::sin(yaw_)}; }
Vec3 EditorCamera::up_vector() const { return cross(right_vector(), look_vector()); }

void EditorCamera::look_at(Vec3 position, Vec3 target) {
    position_ = position;
    focus_ = target;
    const Vec3 f = normalize(target - position);
    pitch_ = std::asin(std::clamp(f.y, -1.0f, 1.0f));
    pitch_ = std::clamp(pitch_, -kMaxPitch, kMaxPitch);
    yaw_ = std::atan2(-f.x, -f.z);
}

void EditorCamera::focus_on(Vec3 centre, float radius) {
    radius = std::max(radius, 0.5f);
    const float half_fov = fov_y_degrees * kPi / 360.0f;
    const float distance = radius / std::sin(half_fov) * 1.1f;  // whole box in view, a little margin
    position_ = centre - look_vector() * distance;
    focus_ = centre;
}

void EditorCamera::update(const CameraInput& in) {
    // Turning with , and . orbits the focus point, as in Studio after F.
    if (in.turn != 0) {
        const float angle = float(in.turn) * kPi / 12;  // 15 degrees per press
        const Vec3 offset = position_ - focus_;
        const float c = std::cos(angle), s = std::sin(angle);
        position_ = focus_ + Vec3{c * offset.x + s * offset.z, offset.y, -s * offset.x + c * offset.z};
        yaw_ += angle;
    }

    // Looking around turns the camera in place.
    if (in.look_dx != 0 || in.look_dy != 0) {
        const float distance = length(focus_ - position_);
        yaw_ -= in.look_dx * look_speed;
        pitch_ = std::clamp(pitch_ - in.look_dy * look_speed, -kMaxPitch, kMaxPitch);
        focus_ = position_ + look_vector() * distance;  // keep orbiting what is now in front
    }

    const float distance = std::max(length(focus_ - position_), 4.0f);
    if (in.pan_dx != 0 || in.pan_dy != 0) {
        // Scale so the point under the pointer roughly follows the mouse.
        const float studs_per_pixel =
            2 * distance * std::tan(fov_y_degrees * kPi / 360.0f) / std::max(in.viewport_height, 1.0f);
        const Vec3 move = right_vector() * (-in.pan_dx * studs_per_pixel) + up_vector() * (in.pan_dy * studs_per_pixel);
        position_ += move;
        focus_ += move;
    }

    if (in.zoom != 0) {
        const Vec3 dir = length(in.zoom_direction) > 0 ? normalize(in.zoom_direction) : look_vector();
        // Bigger steps far away, small ones up close, like Studio.
        const Vec3 move = dir * (in.zoom * std::max(distance * 0.15f, 1.0f));
        position_ += move;
        if (dot(focus_ - position_, look_vector()) < 1)  // passed the focus point: push it ahead
            focus_ = position_ + look_vector() * 4.0f;
    }

    Vec3 walk{};
    if (in.forward) walk += look_vector();
    if (in.back) walk += -look_vector();
    if (in.right) walk += right_vector();
    if (in.left) walk += -right_vector();
    if (in.up) walk += Vec3{0, 1, 0};
    if (in.down) walk += Vec3{0, -1, 0};
    if (length(walk) > 0) {
        const Vec3 move = normalize(walk) * (move_speed * (in.slow ? 0.25f : 1.0f) * in.dt);
        position_ += move;
        focus_ += move;
    }
}

Mat4 EditorCamera::view() const {
    return view_from_axes(position_, right_vector(), up_vector(), -look_vector());
}

Mat4 EditorCamera::projection(float aspect) const {
    return perspective(fov_y_degrees * kPi / 180.0f, aspect, near_z, far_z);
}

Ray EditorCamera::ray(float ndc_x, float ndc_y, float aspect) const {
    const float t = std::tan(fov_y_degrees * kPi / 360.0f);
    const Vec3 d = look_vector() + right_vector() * (ndc_x * t * aspect) + up_vector() * (ndc_y * t);
    return {position_, normalize(d)};
}

std::array<float, 9> EditorCamera::rotation_rows() const {
    const Vec3 r = right_vector(), u = up_vector(), b = -look_vector();
    return {r.x, u.x, b.x, r.y, u.y, b.y, r.z, u.z, b.z};
}

}  // namespace goblocks::render
