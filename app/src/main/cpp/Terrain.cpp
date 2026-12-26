#include "Terrain.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr unsigned kIterations = 500;
constexpr float kSamplesPerMetre = 100.0f;

struct Hit { float x, y, along, alongOther; };

// Intersects the infinite lines through p1-p2 and p3-p4. Returns false if they are parallel.
bool intersect(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, Hit& hit) {
    const float denom = (y4 - y3) * (x2 - x1) - (x4 - x3) * (y2 - y1);
    if (denom == 0) return false;
    hit.along = ((x4 - x3) * (y1 - y3) - (y4 - y3) * (x1 - x3)) / denom;
    hit.alongOther = ((x2 - x1) * (y1 - y3) - (y2 - y1) * (x1 - x3)) / denom;
    hit.x = x1 + hit.along * (x2 - x1);
    hit.y = y1 + hit.along * (y2 - y1);
    return true;
}
}

Terrain::Terrain(float widthMetres, float depthMetres)
    : m_width(widthMetres), m_depth(depthMetres),
      m_columns(unsigned(std::lround(widthMetres * kSamplesPerMetre)) + 1),
      m_rows(unsigned(std::lround(depthMetres * kSamplesPerMetre)) + 1),
      m_heights(size_t(m_columns) * m_rows, 0.0f),
      m_random(std::random_device{}()) {}

bool Terrain::update() {
    if (m_iteration >= kIterations) return false;
    iterateFaultFormation(0.005f);
    smooth(0.1f);
    ++m_iteration;
    return true;
}

void Terrain::reset() {
    std::fill(m_heights.begin(), m_heights.end(), 0.0f);
    m_iteration = 0;
}

float Terrain::maxHeight() const { return *std::max_element(m_heights.begin(), m_heights.end()); }

float Terrain::heightAt(float x, float y) const {
    const long column = std::lround(x / m_width * (m_columns - 1)), row = std::lround(y / m_depth * (m_rows - 1));
    if (column < 0 || row < 0 || column >= long(m_columns) || row >= long(m_rows)) return 0;
    return m_heights[size_t(row) * m_columns + size_t(column)];
}

// Each fault starts on its parent's line and runs until it meets the border or an older fault.
void Terrain::buildFaultTree(FaultTree& tree) {
    const float right = float(m_columns - 1), top = float(m_rows - 1);
    std::uniform_real_distribution<float> distX(0, right), distY(0, top);
    std::uniform_real_distribution<float> distAlong(0.25f, 0.75f);
    std::uniform_real_distribution<float> distAngle(-float(M_PI) / 4, float(M_PI) / 4);

    tree[0].start = {distX(m_random), distY(m_random)};
    tree[0].end = {distX(m_random), distY(m_random)};

    for (unsigned i = 1; i < tree.size(); ++i) {
        const unsigned parentIndex = (i - 1) / 2;
        const Fault& parent = tree[parentIndex];
        const float dx = parent.end.x - parent.start.x, dy = parent.end.y - parent.start.y;
        const float t = distAlong(m_random);
        const float x = parent.start.x + t * dx, y = parent.start.y + t * dy;

        // Head away from the parent, within 45 degrees of perpendicular.
        const float side = (i & 1) ? 1.0f : -1.0f;  // odd indices are left children
        const float lx = -dy * side, ly = dx * side;
        const float theta = distAngle(m_random);
        float x2 = x + lx * std::cos(theta) - ly * std::sin(theta);
        float y2 = y + lx * std::sin(theta) + ly * std::cos(theta);

        Hit hit;
        // The first border may lengthen the segment; everything after can only clip it.
        if (intersect(x, y, x2, y2, 0, 0, right, 0, hit) && hit.along > 0) { x2 = hit.x; y2 = hit.y; }
        auto clip = [&](float ax, float ay, float bx, float by) {
            if (intersect(x, y, x2, y2, ax, ay, bx, by, hit) && hit.along > 0 && hit.along < 1 &&
                hit.alongOther > 0 && hit.alongOther < 1) { x2 = hit.x; y2 = hit.y; }
        };
        clip(right, 0, right, top);
        clip(right, top, 0, top);
        clip(0, top, 0, 0);
        for (unsigned a = parentIndex; a > 0;) {
            a = (a - 1) / 2;
            clip(tree[a].start.x, tree[a].start.y, tree[a].end.x, tree[a].end.y);
        }
        tree[i] = {{x, y}, {x2, y2}};
    }
}

void Terrain::iterateFaultFormation(float amplitude) {
    FaultTree tree;
    buildFaultTree(tree);

    // The edges stay at zero so that the terrain meets the surface it sits on.
    for (unsigned y = 1; y + 1 < m_rows; ++y)
        for (unsigned x = 1; x + 1 < m_columns; ++x) {
            unsigned node = 0;
            float amp = amplitude, h = 0;
            for (unsigned d = 0; d < kTreeDepth; ++d, amp /= 2) {
                const Fault& f = tree[node];
                const bool right = (x - f.start.x) * (f.end.y - f.start.y) - (f.end.x - f.start.x) * (y - f.start.y) > 0;
                h += right ? amp : -amp;
                node = 2 * node + (right ? 2 : 1);
            }
            float& height = m_heights[y * m_columns + x];
            height = std::max(0.0f, height + h * edgeFalloff(float(x), float(y)));
        }
}

// Erosion: a low-pass filter run in both directions along every row, then every column.
void Terrain::smooth(float filter) {
    auto pass = [&](size_t start, ptrdiff_t step, unsigned count) {
        float prev = m_heights[start];
        size_t at = start;
        for (unsigned i = 0; i < count; ++i) {
            at += step;
            prev = m_heights[at] = filter * prev + (1 - filter) * m_heights[at];
        }
    };
    const ptrdiff_t w = m_columns;
    for (unsigned y = 1; y + 1 < m_rows; ++y) {
        pass(y * w, 1, m_columns - 2);
        pass(y * w + w - 1, -1, m_columns - 2);
    }
    for (unsigned x = 1; x + 1 < m_columns; ++x) {
        pass(x, w, m_rows - 2);
        pass(x + w * (m_rows - 1), -w, m_rows - 2);
    }
}

// 0 at the border, rising to 1 in the middle.
float Terrain::edgeFalloff(float x, float y) const {
    const float w2 = m_columns / 2.0f, h2 = m_rows / 2.0f;
    const float dx = 1 - std::abs(w2 - x) / w2, dy = 1 - std::abs(h2 - y) / h2;
    return std::min(dx * dy * 4.0f, 1.0f);
}
