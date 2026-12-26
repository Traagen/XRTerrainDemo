#pragma once
#include "Common.h"
#include <cmath>

// Column-major 4x4 matrix for column vectors, matching GLSL.
struct Mat4 {
    float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
};

inline Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a.m[k * 4 + row] * b.m[c * 4 + k];
            r.m[c * 4 + row] = s;
        }
    return r;
}

inline Mat4 fromPose(const XrPosef& pose) {
    const auto& q = pose.orientation;
    const auto& p = pose.position;
    Mat4 r;
    r.m[0] = 1 - 2 * (q.y * q.y + q.z * q.z); r.m[1] = 2 * (q.x * q.y + q.w * q.z); r.m[2] = 2 * (q.x * q.z - q.w * q.y);
    r.m[4] = 2 * (q.x * q.y - q.w * q.z); r.m[5] = 1 - 2 * (q.x * q.x + q.z * q.z); r.m[6] = 2 * (q.y * q.z + q.w * q.x);
    r.m[8] = 2 * (q.x * q.z + q.w * q.y); r.m[9] = 2 * (q.y * q.z - q.w * q.x); r.m[10] = 1 - 2 * (q.x * q.x + q.y * q.y);
    r.m[12] = p.x; r.m[13] = p.y; r.m[14] = p.z;
    return r;
}

// Inverse of a rotation + translation matrix.
inline Mat4 rigidInverse(const Mat4& a) {
    Mat4 r;
    for (int c = 0; c < 3; ++c)
        for (int row = 0; row < 3; ++row) r.m[c * 4 + row] = a.m[row * 4 + c];
    for (int row = 0; row < 3; ++row)
        r.m[12 + row] = -(a.m[row * 4] * a.m[12] + a.m[row * 4 + 1] * a.m[13] + a.m[row * 4 + 2] * a.m[14]);
    return r;
}

// Off-centre projection for Vulkan clip space (y down, depth 0..1).
inline Mat4 projection(const XrFovf& fov, float nearZ, float farZ) {
    const float l = std::tan(fov.angleLeft), r = std::tan(fov.angleRight);
    const float u = std::tan(fov.angleUp), d = std::tan(fov.angleDown);
    Mat4 p;
    p.m[0] = 2 / (r - l);
    p.m[5] = 2 / (d - u);
    p.m[8] = (r + l) / (r - l);
    p.m[9] = (u + d) / (d - u);
    p.m[10] = -farZ / (farZ - nearZ);
    p.m[11] = -1;
    p.m[14] = -(farZ * nearZ) / (farZ - nearZ);
    p.m[15] = 0;
    return p;
}
