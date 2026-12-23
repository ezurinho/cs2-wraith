#pragma once

#include <cmath>
#include <cstdint>

namespace wraith {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct ViewMatrix {
    float m[16]{};

    // CS2 stores the view-projection row-major; the w component is row 3.
    // Screen Y is flipped because the game's clip space has +Y up.
    bool world_to_screen(const Vec3& p, float width, float height, Vec2& out) const {
        const float w = m[12] * p.x + m[13] * p.y + m[14] * p.z + m[15];
        if (!(w > 0.01f) || !std::isfinite(w)) {
            return false;
        }
        const float x = m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3];
        const float y = m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7];
        if (!std::isfinite(x) || !std::isfinite(y)) {
            return false;
        }
        out.x = (width * 0.5f) * (1.0f + x / w);
        out.y = (height * 0.5f) * (1.0f - y / w);
        return true;
    }
};

inline float distance_3d(const Vec3& a, const Vec3& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

// 1.15.0: game world units are inches. 1 meter = 39.37 units.
inline constexpr float kUnitsPerMeter = 39.3701f;
inline float units_to_meters(float units) { return units / kUnitsPerMeter; }

// 1.10.0: eye angles -> forward vector. In Source, pitch up is negative.
inline constexpr float kPi = 3.14159265f;
inline constexpr float kDeg2Rad = kPi / 180.0f;

inline Vec3 look_dir(float pitch_deg, float yaw_deg) {
    const float p = pitch_deg * kDeg2Rad;
    const float y = yaw_deg * kDeg2Rad;
    return Vec3{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), -std::sin(p)};
}

inline constexpr float kAimWarnDegrees = 8.0f;
inline constexpr float kAimWarnRange = 2000.0f;

// True when the view angles at `from` point at `target` inside the warning cone.
inline bool aiming_at(const Vec3& from, float pitch_deg, float yaw_deg, const Vec3& target,
                      float max_dist) {
    const Vec3 d = look_dir(pitch_deg, yaw_deg);
    const float dx = target.x - from.x;
    const float dy = target.y - from.y;
    const float dz = target.z - from.z;
    const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!(len > 0.01f) || len > max_dist) return false;
    const float dot = (d.x * dx + d.y * dy + d.z * dz) / len;
    return dot >= std::cos(kAimWarnDegrees * kDeg2Rad);
}

}  // namespace wraith
