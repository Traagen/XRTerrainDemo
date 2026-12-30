#include "RailedTable.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kPixel = 0.01f;                          // metres, in the map of heights
constexpr float kReach = 4.6f;                           // from the level surface's middle to the sides of the map
constexpr float kLowest = -0.03f, kHighest = 0.13f;      // compared to the cloth, for what can belong to the table's top
constexpr float kSteepest = 0.3f;                        // y of a normal, so that a blurred edge still counts
constexpr float kMostGap = 0.08f;                        // in the top, before that counts as its edge
constexpr float kColumn = 0.02f, kCorner = 0.2f;         // between measurements along a side, and what they leave out at its ends
constexpr float kSameEdge = 0.02f;                       // how far measurements of a straight side can stray from it
constexpr float kMinAgreeing = 0.5f;                     // part of the measurements along each side. The others meet pockets, or things in the way
constexpr float kMinTableHeight = 0.6f, kMinSide = 0.8f, kMaxWidth = 2.5f, kMaxLength = 4.3f;  // metres
constexpr float kMinRim = 0.015f, kMaxRim = 0.09f;       // height of the rails above the cloth
constexpr float kMinRail = 0.05f, kMaxRail = 0.3f;       // their width, with the cushions
constexpr float kLevel = 0.012f;                         // how far the cloth beside the rails can differ from its middle

float median(std::vector<float>& values) {
    const auto middle = values.begin() + values.size() / 2;
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

// The heights around a surface, in its space, as seen from above. Unknown ones are NAN.
class HeightMap {
public:
    HeightMap(const Surface& level, const std::vector<Triangle>& room) : m_heights(size_t(kSize) * kSize, NAN) {
        const Mat4 toSurface = rigidInverse(fromPose(level.pose()));
        for (const Triangle& t : room) {
            if (t.up < kSteepest) continue;
            const float y = t.a.y - level.pose().position.y;
            if (y < 3 * kLowest || y > 2 * kHighest) continue;
            add(transformPoint(toSurface, t.a), transformPoint(toSurface, t.b), transformPoint(toSurface, t.c));
        }
    }

    float at(float x, float z) const {
        const int column = int(std::floor((x + kReach) / kPixel)), row = int(std::floor((z + kReach) / kPixel));
        return column < 0 || row < 0 || column >= kSize || row >= kSize ? NAN : m_heights[size_t(row) * kSize + column];
    }

private:
    static constexpr int kSize = int(2 * kReach / kPixel);

    void add(XrVector3f a, XrVector3f b, XrVector3f c) {
        const auto [x0, x1] = std::minmax({a.x, b.x, c.x});
        const auto [z0, z1] = std::minmax({a.z, b.z, c.z});
        const float area = (b.x - a.x) * (c.z - a.z) - (c.x - a.x) * (b.z - a.z);
        if (std::abs(area) < 1e-9f || x1 < -kReach || z1 < -kReach || x0 > kReach || z0 > kReach) return;
        auto pixel = [](float v) { return std::clamp(int((v + kReach) / kPixel), 0, kSize - 1); };
        for (int row = pixel(z0); row <= pixel(z1); ++row)
            for (int column = pixel(x0); column <= pixel(x1); ++column) {
                const float px = (column + 0.5f) * kPixel - kReach - a.x, pz = (row + 0.5f) * kPixel - kReach - a.z;
                const float v = (px * (c.z - a.z) - (c.x - a.x) * pz) / area, w = ((b.x - a.x) * pz - px * (b.z - a.z)) / area;
                if (v < 0 || w < 0 || v + w > 1) continue;
                float& height = m_heights[size_t(row) * kSize + column];
                height = std::fmax(height, a.y + v * (b.y - a.y) + w * (c.y - a.y));
            }
    }

    std::vector<float> m_heights;
};

// A rectangle in the surface's space, and its sides: to the right, front, left and back.
struct Frame {
    float x = 0, z = 0, angle = 0;
    std::array<float, 4> out{};  // how far each side is from the middle

    float along(int side) const { return out[(side + 1) % 4] + out[(side + 3) % 4]; }  // how long a side is
    // A point this far out from the middle towards a side, and this far along the side.
    XrVector2f point(int side, float outwards, float sideways) const {
        const float a = angle + side * kPi / 2, c = std::cos(a), s = std::sin(a);
        return {x + outwards * c - sideways * s, z + outwards * s + sideways * c};
    }
    // Where the middles of the measurements along a side are.
    template <class F> void walk(int side, F visit) const {
        for (float at = kCorner - out[(side + 3) % 4]; at <= out[(side + 1) % 4] - kCorner; at += kColumn) visit(at);
    }
    void centre() {
        const XrVector2f middle = point(0, (out[0] - out[2]) / 2, (out[1] - out[3]) / 2);
        x = middle.x;
        z = middle.y;
        out[0] = out[2] = (out[0] + out[2]) / 2;
        out[1] = out[3] = (out[1] + out[3]) / 2;
    }
};

class Search {
public:
    Search(const Surface& level, const std::vector<Triangle>& room) : m_map(level, room) {
        const Surface::Rectangle bounds = level.bounds();
        m_frame = {bounds.x, bounds.z, 0, {bounds.width / 2, bounds.depth / 2, bounds.width / 2, bounds.depth / 2}};
    }

    std::optional<Surface> run(const XrPosef& pose) {
        // Each round measures the sides along more of their length, and closer to a right angle.
        for (int round = 0; round < 3; ++round)
            if (!findCloth() || !findEdges()) return std::nullopt;
        const float width = 2 * m_frame.out[0], depth = 2 * m_frame.out[1];
        if (std::min(width, depth) < kMinSide || std::min(width, depth) > kMaxWidth || std::max(width, depth) > kMaxLength) return std::nullopt;
        const auto top = findTop();
        if (!top) return std::nullopt;

        const float half = std::atan2(pose.orientation.y, pose.orientation.w) - m_frame.angle / 2;
        XrPosef result{{0, std::sin(half), 0, std::cos(half)}, transform(pose, {m_frame.x, 0, m_frame.z})};
        result.position.y = pose.position.y + *top;
        return Surface(result, width, depth);
    }

private:
    // The height in the middle of the table, where there are no rails.
    bool findCloth() {
        std::vector<float> heights;
        for (float u = -0.5f; u <= 0.5f; u += 0.05f)
            for (float v = -0.5f; v <= 0.5f; v += 0.05f) {
                const XrVector2f p = m_frame.point(0, u * m_frame.out[0], v * m_frame.out[1]);
                const float height = m_map.at(p.x, p.y);
                if (!std::isnan(height)) heights.push_back(height);
            }
        if (heights.size() < 100) return false;
        m_cloth = median(heights);
        return true;
    }

    // Moves the sides to where the top ends, and turns them to fit.
    bool findEdges() {
        std::array<std::vector<XrVector2f>, 4> edges;  // relative to the middle, along the frame's axes
        for (int side = 0; side < 4; ++side) {
            m_frame.walk(side, [&](float at) {
                float last = 0;
                for (float out = 0; out - last < kMostGap && out < kMaxLength; out += kPixel) {
                    const XrVector2f p = m_frame.point(side, out, at);
                    const float height = m_map.at(p.x, p.y) - m_cloth;
                    if (height > kLowest && height < kHighest) last = out;
                }
                edges[side].push_back({last + kPixel / 2, at});
            });
            if (edges[side].size() < 10) return false;
        }

        // The turn that makes the most measurements of each side line up.
        std::vector<float> outs;
        auto measure = [&](int side, float turn, float& agreeing) {
            const float c = std::cos(turn), s = std::sin(turn);
            outs.clear();
            for (const XrVector2f& e : edges[side]) outs.push_back(e.x * c + e.y * s);
            const float middle = median(outs);
            agreeing = 0;
            float sum = 0, weights = 0;
            for (float o : outs) {
                const float away = (o - middle) / kSameEdge, weight = std::max(0.0f, 1 - away * away);
                agreeing += std::abs(away) < 1;
                sum += o * weight;
                weights += weight;
            }
            agreeing /= outs.size();
            return std::pair{sum / weights, weights};
        };
        float turn = 0, best = 0, agreeing = 0;
        for (int step = -50; step <= 50; ++step) {
            const float t = step * 0.1f * kPi / 180;
            float score = 0;
            for (int side = 0; side < 4; ++side) score += measure(side, t, agreeing).second;
            if (score > best) { best = score; turn = t; }
        }
        for (int side = 0; side < 4; ++side) {
            m_frame.out[side] = measure(side, turn, agreeing).first;
            m_agreeing[side] = agreeing;
        }
        m_frame.angle += turn;
        m_frame.centre();
        return true;
    }

    // The height of the rails, if they are there on every side.
    std::optional<float> findTop() const {
        std::vector<float> rims, heights;
        for (int side = 0; side < 4; ++side) {
            if (m_agreeing[side] < kMinAgreeing) return std::nullopt;
            // How the height changes from the edge inwards, for most of the side.
            std::vector<float> profile;
            for (float in = kPixel; in < kMaxRail + 0.15f; in += kPixel) {
                heights.clear();
                m_frame.walk(side, [&](float at) {
                    const XrVector2f p = m_frame.point(side, m_frame.out[side] - in, at);
                    const float height = m_map.at(p.x, p.y);
                    if (!std::isnan(height)) heights.push_back(height - m_cloth);
                });
                profile.push_back(heights.size() < 10 ? NAN : median(heights));
            }
            const auto highest = std::max_element(profile.begin(), profile.begin() + int(kMaxRail / kPixel));
            const float rim = *highest;
            if (!(rim > kMinRim && rim < kMaxRim)) return std::nullopt;
            const auto cloth = std::find_if(highest, profile.end(), [&](float h) { return h < rim / 2; });
            const float width = float(cloth - profile.begin()) * kPixel;
            if (width < kMinRail || width > kMaxRail || !(std::abs(profile.back()) < kLevel)) return std::nullopt;
            rims.push_back(rim);
        }
        return m_cloth + median(rims);
    }

    HeightMap m_map;
    Frame m_frame;
    float m_cloth = 0;                  // its height in the surface's space
    std::array<float, 4> m_agreeing{};  // part of the measurements of each side
};
}

std::optional<Surface> findRails(const Surface& level, const std::vector<Triangle>& room, float floor) {
    if (level.pose().position.y - floor < kMinTableHeight) return std::nullopt;
    return Search(level, room).run(level.pose());
}
