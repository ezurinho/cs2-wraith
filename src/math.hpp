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

}  // namespace wraith
