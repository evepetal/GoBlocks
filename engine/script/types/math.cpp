#include "math.hpp"

#include <algorithm>

namespace goblocks::script::math {

Mat3 from_quaternion(float x, float y, float z, float w) {
    float n = std::sqrt(x * x + y * y + z * z + w * w);
    if (n == 0) return Mat3{1, 0, 0, 0, 1, 0, 0, 0, 1};
    x /= n; y /= n; z /= n; w /= n;
    return {1 - 2 * (y * y + z * z), 2 * (x * y - z * w),     2 * (x * z + y * w),
            2 * (x * y + z * w),     1 - 2 * (x * x + z * z), 2 * (y * z - x * w),
            2 * (x * z - y * w),     2 * (y * z + x * w),     1 - 2 * (x * x + y * y)};
}

void to_quaternion(const Mat3& m, float& x, float& y, float& z, float& w) {
    // Shepperd's method: pick the largest diagonal term for stability.
    float trace = m[0] + m[4] + m[8];
    if (trace > 0) {
        float s = std::sqrt(trace + 1) * 2;
        w = s / 4;
        x = (m[7] - m[5]) / s;
        y = (m[2] - m[6]) / s;
        z = (m[3] - m[1]) / s;
    } else if (m[0] > m[4] && m[0] > m[8]) {
        float s = std::sqrt(1 + m[0] - m[4] - m[8]) * 2;
        w = (m[7] - m[5]) / s;
        x = s / 4;
        y = (m[1] + m[3]) / s;
        z = (m[2] + m[6]) / s;
    } else if (m[4] > m[8]) {
        float s = std::sqrt(1 + m[4] - m[0] - m[8]) * 2;
        w = (m[2] - m[6]) / s;
        x = (m[1] + m[3]) / s;
        y = s / 4;
        z = (m[5] + m[7]) / s;
    } else {
        float s = std::sqrt(1 + m[8] - m[0] - m[4]) * 2;
        w = (m[3] - m[1]) / s;
        x = (m[2] + m[6]) / s;
        y = (m[5] + m[7]) / s;
        z = s / 4;
    }
}

Mat3 from_axis_angle(Vector3 axis, float angle) {
    Vector3 a = unit(axis);
    float s = std::sin(angle / 2);
    return from_quaternion(a.x * s, a.y * s, a.z * s, std::cos(angle / 2));
}

Mat3 orthonormalize(const Mat3& m) {
    Vector3 z = unit(column(m, 2));
    Vector3 y = column(m, 1);
    Vector3 x = unit(cross(y, z));
    y = cross(z, x);
    return from_columns(x, y, z);
}

CFrame compose(const CFrame& a, const CFrame& b) {
    CFrame r;
    r.rot = mul(a.rot, b.rot);
    r.pos = add(a.pos, mul(a.rot, b.pos));
    return r;
}

CFrame inverse(const CFrame& c) {
    CFrame r;
    r.rot = transpose(c.rot);
    r.pos = scale(mul(r.rot, c.pos), -1);
    return r;
}

CFrame lerp(const CFrame& a, const CFrame& b, float t) {
    float ax, ay, az, aw, bx, by, bz, bw;
    to_quaternion(a.rot, ax, ay, az, aw);
    to_quaternion(b.rot, bx, by, bz, bw);
    float d = ax * bx + ay * by + az * bz + aw * bw;
    if (d < 0) {  // take the short way round
        bx = -bx; by = -by; bz = -bz; bw = -bw; d = -d;
    }
    float wa, wb;
    if (d > 0.9995f) {  // nearly equal: linear is accurate and avoids 0/0
        wa = 1 - t;
        wb = t;
    } else {
        float theta = std::acos(std::clamp(d, -1.f, 1.f));
        float s = std::sin(theta);
        wa = std::sin((1 - t) * theta) / s;
        wb = std::sin(t * theta) / s;
    }
    CFrame r;
    r.rot = from_quaternion(wa * ax + wb * bx, wa * ay + wb * by, wa * az + wb * bz, wa * aw + wb * bw);
    r.pos = lerp(a.pos, b.pos, t);
    return r;
}

namespace {
// How close the middle angle's cosine must be to 0 before the lock needs
// care. Both are measured values; see orientation_of in
// engine/core/instance.cpp, which explains the method and holds the same
// maths in degrees for the Orientation property. Keep the two in step.
constexpr double kNearLock = 1e-2;  // within about 0.6 degrees of +-90
constexpr double kLock = 1e-5;      // the last angle is lost in rounding error
constexpr double kTwoPi = 2 * 3.14159265358979323846;
}  // namespace

void to_euler_yxz(const Mat3& m, double& x, double& y, double& z) {
    // R = Ry * Rx * Rz has (sy cx, -sx, cy cx) as its last column and
    // (cx sz, cx cz, -sx) as its middle row.
    double cos_x = std::hypot(double(m[2]), double(m[8]));
    x = std::atan2(-double(m[5]), cos_x);
    if (cos_x > kNearLock) {
        y = std::atan2(double(m[2]), double(m[8]));
        z = std::atan2(double(m[3]), double(m[4]));
        return;
    }
    // Near x = +-90 only y - z (at +90) or y + z (at -90) is well defined:
    // m[0] is its cosine and -m[6] its sine.
    z = cos_x > kLock ? std::atan2(double(m[3]), double(m[4])) : 0.0;
    double sign = m[5] < 0 ? 1.0 : -1.0;
    y = std::remainder(std::atan2(-double(m[6]), double(m[0])) + sign * z, kTwoPi);
}

void to_euler_xyz(const Mat3& m, double& x, double& y, double& z) {
    // R = Rx * Ry * Rz has (cy cz, -cy sz, sy) as its first row and
    // (sy, -sx cy, cx cy) as its last column.
    double cos_y = std::hypot(double(m[0]), double(m[1]));
    y = std::atan2(double(m[2]), cos_y);
    if (cos_y > kNearLock) {
        x = std::atan2(-double(m[5]), double(m[8]));
        z = std::atan2(-double(m[1]), double(m[0]));
        return;
    }
    // Near y = +-90 only z + x (at +90) or z - x (at -90) is well defined:
    // m[4] is its cosine and m[3] its sine.
    z = cos_y > kLock ? std::atan2(-double(m[1]), double(m[0])) : 0.0;
    double sign = m[2] > 0 ? 1.0 : -1.0;
    x = std::remainder(sign * (std::atan2(double(m[3]), double(m[4])) - z), kTwoPi);
}

}  // namespace goblocks::script::math
