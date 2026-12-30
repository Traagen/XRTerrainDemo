#include "SimulatedRoom.h"
#include "XrMath.h"
#include <algorithm>
#include <map>
#include <random>
#include <tuple>
#include <utility>

namespace {
constexpr float kPi = 3.14159265f;
constexpr int kPixels = 128;          // to a side of the depth images
constexpr float kTangent = 0.9f;      // of half the field of view
constexpr float kFarthest = 5;        // metres
constexpr float kBlock = 1.2f;        // metres to a side of the blocks of the mesh

XrVector3f turned(XrVector3f p, float degrees) {
    const float c = std::cos(degrees * kPi / 180), s = std::sin(degrees * kPi / 180);
    return {p.x * c + p.z * s, p.y, p.z * c - p.x * s};
}

struct Camera { XrVector3f eye, right, up, forward; };

Camera lookAt(XrVector3f eye, XrVector3f target) {
    const XrVector3f forward = normalize(target - eye), right = normalize(cross(forward, {0, 1, 0}));
    return {eye, right, cross(right, forward), forward};
}
}

SimulatedRoom::Distance SimulatedRoom::box(XrVector3f centre, XrVector3f size, float degrees, float round) {
    return [=](XrVector3f p) {
        p = turned(p - centre, -degrees);
        const XrVector3f q{std::abs(p.x) - size.x / 2 + round, std::abs(p.y) - size.y / 2 + round, std::abs(p.z) - size.z / 2 + round};
        const XrVector3f outside{std::max(q.x, 0.0f), std::max(q.y, 0.0f), std::max(q.z, 0.0f)};
        return std::sqrt(dot(outside, outside)) + std::min(std::max({q.x, q.y, q.z}), 0.0f) - round;
    };
}

SimulatedRoom::Distance SimulatedRoom::cylinder(XrVector3f base, float radius, float height) {
    return [=](XrVector3f p) {
        const float side = std::hypot(p.x - base.x, p.z - base.z) - radius, end = std::max(base.y - p.y, p.y - base.y - height);
        return std::hypot(std::max(side, 0.0f), std::max(end, 0.0f)) + std::min(std::max(side, end), 0.0f);
    };
}

SimulatedRoom::Distance SimulatedRoom::ball(XrVector3f centre, float radius) {
    return [=](XrVector3f p) { return std::sqrt(dot(p - centre, p - centre)) - radius; };
}

SimulatedRoom::Distance SimulatedRoom::place(Distance thing, float x, float z, float degrees) {
    return [=, thing = std::move(thing)](XrVector3f p) { return thing(turned(p - XrVector3f{x, 0, z}, -degrees)); };
}

SimulatedRoom::Distance SimulatedRoom::cut(Distance thing, Distance hole) {
    return [thing = std::move(thing), hole = std::move(hole)](XrVector3f p) { return std::max(thing(p), -hole(p)); };
}

SimulatedRoom::Distance SimulatedRoom::together(std::vector<Distance> things) {
    return [things = std::move(things)](XrVector3f p) {
        float nearest = 1e9f;
        for (const Distance& d : things) nearest = std::min(nearest, d(p));
        return nearest;
    };
}

float SimulatedRoom::distance(XrVector3f p) const {
    float nearest = 1e9f;
    for (const Distance& d : m_things) nearest = std::min(nearest, d(p));
    return nearest;
}

std::vector<SimulatedRoom::View> SimulatedRoom::walk(float x, float z, float width, float depth, float degrees, float distance, float from, float to) {
    constexpr int kViews = 48;
    std::vector<View> views;
    const int count = std::max(4, int(kViews * (to - from)));
    for (int i = 0; i < count; ++i) {
        const float a = 2 * kPi * (from + (to - from) * i / count);
        const XrVector3f way{std::cos(a), 0, std::sin(a)};
        const XrVector3f eye = turned({way.x * (width / 2 + distance), 1.65f, way.z * (depth / 2 + distance)}, degrees);
        // The head turns from side to side and nods, between the far side and one's own feet.
        const float part = 0.55f * std::sin(i * 2.4f);
        const XrVector3f target = turned({way.x * width / 2 * part, 0.7f, way.z * depth / 2 * part}, degrees);
        views.push_back({eye + XrVector3f{x, 0, z}, target + XrVector3f{x, 0, z}});
    }
    return views;
}

std::vector<SimulatedRoom::Image> SimulatedRoom::look(const std::vector<View>& views) const {
    std::vector<Image> images;
    for (const View& view : views) {
        const Camera camera = lookAt(view.eye, view.target);
        std::vector<float> depths(kPixels * kPixels);
        for (int i = 0; i < kPixels * kPixels; ++i) {
            const float u = ((i % kPixels + 0.5f) / kPixels * 2 - 1) * kTangent, v = (1 - (i / kPixels + 0.5f) / kPixels * 2) * kTangent;
            const XrVector3f ray = camera.forward + camera.right * u + camera.up * v;
            const float length = std::sqrt(dot(ray, ray));
            float t = 0.1f;  // along the ray's depth
            for (int step = 0; step < 200 && t < kFarthest; ++step) {
                const float d = distance(camera.eye + ray * t);
                if (d < 0.001f) break;
                t += d / length;
            }
            depths[i] = t < kFarthest ? t : 0;
        }
        images.push_back({view, std::move(depths)});
    }
    return images;
}

std::vector<Submesh> SimulatedRoom::scan(const std::vector<Image>& images, const Sight& sight, float reach, float height) {
    std::mt19937 random(sight.seed);
    std::normal_distribution<float> normal;
    // The grid doesn't line up with anything in the room, except that both are level.
    const XrVector3f corner{-reach + 0.013f, -0.2f + 0.021f * float(sight.seed % 3), -reach + 0.007f};
    const float voxel = sight.voxel, truncation = 3 * voxel;
    const int nx = int(2 * reach / voxel), ny = int((height + 0.2f) / voxel), nz = nx;
    auto index = [&](int x, int y, int z) { return (size_t(z) * ny + y) * nx + x; };
    std::vector<float> sums(size_t(nx) * ny * nz), weights(sums.size());

    std::vector<float> depths(kPixels * kPixels), smooth(depths.size());
    for (const auto& [view, truth] : images) {
        for (size_t i = 0; i < depths.size(); ++i) depths[i] = truth[i] > 0 ? truth[i] + normal(random) * sight.noise * truth[i] * truth[i] : 0;
        for (int i = 0; i < kPixels * kPixels; ++i) {
            float total = 0;
            int count = 0;
            for (int dy = -sight.blur; dy <= sight.blur; ++dy)
                for (int dx = -sight.blur; dx <= sight.blur; ++dx) {
                    const int x = i % kPixels + dx, y = i / kPixels + dy;
                    if (x < 0 || y < 0 || x >= kPixels || y >= kPixels) continue;
                    const float d = depths[size_t(y) * kPixels + x];
                    if (d <= 0 || std::abs(d - depths[i]) > 0.1f * depths[i]) continue;
                    total += d;
                    ++count;
                }
            smooth[i] = depths[i] > 0 && count ? total / count : 0;
        }

        const XrVector3f off{normal(random) * sight.drift, normal(random) * sight.drift, normal(random) * sight.drift};
        const XrVector3f offTarget{normal(random) * sight.drift, normal(random) * sight.drift, normal(random) * sight.drift};
        const Camera believed = lookAt(view.eye + off, view.target + off + offTarget);
        for (int z = 0; z < nz; ++z)
            for (int y = 0; y < ny; ++y)
                for (int x = 0; x < nx; ++x) {
                    const XrVector3f p = corner + XrVector3f{float(x), float(y), float(z)} * voxel - believed.eye;
                    const float depth = dot(p, believed.forward);
                    if (depth < 0.2f) continue;
                    const float u = dot(p, believed.right) / depth / kTangent, v = dot(p, believed.up) / depth / kTangent;
                    if (std::abs(u) >= 1 || std::abs(v) >= 1) continue;
                    const int column = std::min(int((u + 1) / 2 * kPixels), kPixels - 1), row = std::min(int((1 - v) / 2 * kPixels), kPixels - 1);
                    const float seen = smooth[size_t(row) * kPixels + column];
                    if (seen <= 0) continue;
                    const float d = seen - depth;
                    if (d < -truncation) continue;
                    const float weight = 1 / (depth * depth);
                    sums[index(x, y, z)] += weight * std::min(d, truncation);
                    weights[index(x, y, z)] += weight;
                }
    }

    // One vertex in every cell that the surface goes through, in the middle of where it crosses the cell's sides.
    auto value = [&](int x, int y, int z) { return sums[index(x, y, z)] / weights[index(x, y, z)]; };
    auto known = [&](int x, int y, int z) { return weights[index(x, y, z)] > 0; };
    std::vector<XrVector3f> positions;
    std::vector<int> vertices(sums.size(), -1);
    for (int z = 0; z + 1 < nz; ++z)
        for (int y = 0; y + 1 < ny; ++y)
            for (int x = 0; x + 1 < nx; ++x) {
                float corners[8];
                bool complete = true;
                for (int c = 0; c < 8 && complete; ++c) {
                    complete = known(x + (c & 1), y + (c >> 1 & 1), z + (c >> 2));
                    if (complete) corners[c] = value(x + (c & 1), y + (c >> 1 & 1), z + (c >> 2));
                }
                if (!complete) continue;
                XrVector3f sum{0, 0, 0};
                int crossings = 0;
                for (int a = 0; a < 8; ++a)
                    for (int bit : {1, 2, 4}) {
                        const int b = a | bit;
                        if (a == b || (corners[a] < 0) == (corners[b] < 0)) continue;
                        const float t = corners[a] / (corners[a] - corners[b]);
                        sum = sum + XrVector3f{float(a & 1), float(a >> 1 & 1), float(a >> 2)} + XrVector3f{float(bit == 1), float(bit == 2), float(bit == 4)} * t;
                        ++crossings;
                    }
                if (!crossings) continue;
                vertices[index(x, y, z)] = int(positions.size());
                positions.push_back(corner + (XrVector3f{float(x), float(y), float(z)} + sum * (1.0f / crossings)) * voxel);
            }

    // Two triangles across every side of the grid that the surface crosses, in blocks that each have a pose.
    std::map<std::tuple<int, int, int>, std::pair<Submesh, std::map<int, uint32_t>>> blocks;
    auto addTriangle = [&](int a, int b, int c) {
        const XrVector3f p = positions[a];
        const auto key = std::tuple{int(std::floor(p.x / kBlock)), int(std::floor(p.y / kBlock)), int(std::floor(p.z / kBlock))};
        auto [found, isNew] = blocks.try_emplace(key);
        auto& [mesh, used] = found->second;
        if (isNew) {
            const float half = float(blocks.size()) * 0.4f;
            mesh.pose = {{0, std::sin(half), 0, std::cos(half)}, XrVector3f{float(std::get<0>(key)), float(std::get<1>(key)), float(std::get<2>(key))} * kBlock};
        }
        for (int v : {a, b, c}) {
            const auto [local, added] = used.try_emplace(v, uint32_t(mesh.positions.size()));
            if (added) mesh.positions.push_back(transformPoint(rigidInverse(fromPose(mesh.pose)), positions[v]));
            mesh.indices.push_back(local->second);
        }
    };
    for (int z = 1; z + 1 < nz; ++z)
        for (int y = 1; y + 1 < ny; ++y)
            for (int x = 1; x + 1 < nx; ++x) {
                if (!known(x, y, z)) continue;
                const bool inside = value(x, y, z) < 0;
                for (int axis = 0; axis < 3; ++axis) {
                    const int ex = axis == 0, ey = axis == 1, ez = axis == 2;
                    if (!known(x + ex, y + ey, z + ez) || inside == (value(x + ex, y + ey, z + ez) < 0)) continue;
                    // The four cells around this side, counter-clockwise seen from its far end.
                    const int ux = axis == 2, uy = axis == 0, uz = axis == 1, vx = axis == 1, vy = axis == 2, vz = axis == 0;
                    int q[4] = {vertices[index(x - ux - vx, y - uy - vy, z - uz - vz)], vertices[index(x - vx, y - vy, z - vz)],
                                vertices[index(x, y, z)], vertices[index(x - ux, y - uy, z - uz)]};
                    if (std::any_of(q, q + 4, [](int v) { return v < 0; })) continue;
                    if (!inside) std::swap(q[1], q[3]);
                    addTriangle(q[0], q[1], q[2]);
                    addTriangle(q[0], q[2], q[3]);
                }
            }
    std::vector<Submesh> room;
    for (auto& [key, block] : blocks) room.push_back(std::move(block.first));
    return room;
}
