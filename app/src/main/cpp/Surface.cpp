#include "Surface.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace {
constexpr float kSimplify = Surface::kCell;  // steps smaller than this become straight lines
constexpr size_t kMinLoop = 12;              // cell sides; shorter loops are specks

float distanceToLine(XrVector2f p, XrVector2f a, XrVector2f b) {
    const float dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
    return length < 1e-6f ? std::hypot(p.x - a.x, p.y - a.y) : std::abs((p.x - a.x) * dy - (p.y - a.y) * dx) / length;
}

// Douglas-Peucker: adds the points from first up to but not including last that matter.
void simplify(const Surface::Outline& points, size_t first, size_t last, Surface::Outline& result) {
    size_t furthest = first;
    float distance = kSimplify;
    for (size_t i = first + 1; i < last; ++i) {
        const float d = distanceToLine(points[i], points[first], points[last]);
        if (d > distance) { distance = d; furthest = i; }
    }
    if (furthest == first) {
        result.push_back(points[first]);
    } else {
        simplify(points, first, furthest, result);
        simplify(points, furthest, last, result);
    }
}

Surface::Outline smooth(Surface::Outline loop) {
    // Split at the point furthest from the first, so that both halves have distinct ends.
    size_t opposite = 0;
    float distance = 0;
    for (size_t i = 0; i < loop.size(); ++i) {
        const float d = std::hypot(loop[i].x - loop[0].x, loop[i].y - loop[0].y);
        if (d > distance) { distance = d; opposite = i; }
    }
    loop.push_back(loop[0]);
    Surface::Outline result;
    simplify(loop, 0, opposite, result);
    simplify(loop, opposite, loop.size() - 1, result);
    if (result.size() < 3) return {};

    // Round the corners a little, cutting at most a cell and a half from each side.
    for (int pass = 0; pass < 2; ++pass) {
        Surface::Outline rounded;
        for (size_t i = 0; i < result.size(); ++i) {
            const XrVector2f a = result[i], b = result[(i + 1) % result.size()];
            const float length = std::hypot(b.x - a.x, b.y - a.y);
            const float cut = std::min(0.25f, Surface::kCell * 1.5f / std::max(length, 1e-6f));
            rounded.push_back({a.x + (b.x - a.x) * cut, a.y + (b.y - a.y) * cut});
            rounded.push_back({b.x + (a.x - b.x) * cut, b.y + (a.y - b.y) * cut});
        }
        result = std::move(rounded);
    }
    return result;
}
}

Surface::Surface(const XrPosef& pose, float left, float top, int columns, int rows, std::vector<bool> cells)
    : m_pose(pose), m_left(left), m_top(top), m_columns(columns), m_rows(rows),
      m_width(columns * kCell), m_depth(rows * kCell), m_cells(std::move(cells)) {
    findOutlines();
}

Surface::Surface(const XrPosef& pose, float width, float depth)
    : m_pose(pose), m_left(-width / 2), m_top(-depth / 2), m_columns(int(std::ceil(width / kCell))), m_rows(int(std::ceil(depth / kCell))),
      m_width(width), m_depth(depth), m_whole(true), m_cells(size_t(m_columns) * m_rows, true) {
    m_outlines = {{{m_left, m_top}, {-m_left, m_top}, {-m_left, -m_top}, {m_left, -m_top}}};
}

float Surface::area() const { return m_whole ? m_width * m_depth : std::count(m_cells.begin(), m_cells.end(), true) * kCell * kCell; }

Surface::Rectangle Surface::bounds() const { return {m_left + m_width / 2, m_top + m_depth / 2, m_width, m_depth}; }

bool Surface::contains(float x, float z) const {
    if (x > m_left + m_width || z > m_top + m_depth) return false;
    return cell(int(std::floor((x - m_left) / kCell)), int(std::floor((z - m_top) / kCell)));
}

// Follows the sides between inside and outside cells around each loop, then smooths them.
void Surface::findOutlines() {
    // Sides leaving each cell corner, always with the inside to their right: +x, +z, -x, -z.
    constexpr int kStepX[] = {1, 0, -1, 0}, kStepZ[] = {0, 1, 0, -1};
    const int stride = m_columns + 1;
    std::vector<uint8_t> sides(size_t(stride) * (m_rows + 1));
    for (int r = 0; r < m_rows; ++r)
        for (int c = 0; c < m_columns; ++c) {
            if (!cell(c, r)) continue;
            if (!cell(c, r - 1)) sides[size_t(r) * stride + c] |= 1;
            if (!cell(c + 1, r)) sides[size_t(r) * stride + c + 1] |= 2;
            if (!cell(c, r + 1)) sides[size_t(r + 1) * stride + c + 1] |= 4;
            if (!cell(c - 1, r)) sides[size_t(r + 1) * stride + c] |= 8;
        }
    // Every corner has as many sides arriving as leaving, so a walk only ends where it began.
    for (size_t start = 0; start < sides.size(); ++start)
        while (sides[start]) {
            Outline loop;
            int c = int(start % stride), r = int(start / stride);
            while (uint8_t& here = sides[size_t(r) * stride + c]) {
                int d = 0;
                while (!(here & (1 << d))) ++d;
                here &= ~(1 << d);
                // The middle of each side, which already turns staircases into diagonals.
                loop.push_back({m_left + (c + kStepX[d] * 0.5f) * kCell, m_top + (r + kStepZ[d] * 0.5f) * kCell});
                c += kStepX[d];
                r += kStepZ[d];
            }
            if (loop.size() < kMinLoop) continue;
            loop = smooth(std::move(loop));
            if (!loop.empty()) m_outlines.push_back(std::move(loop));
        }
}

Surface::Rectangle Surface::fitRectangle(float x, float z, float maxArea) const {
    const int column = int(std::floor((x - m_left) / kCell)), row = int(std::floor((z - m_top) / kCell));
    if (!cell(column, row)) return {};
    if (m_whole && area() <= maxArea) return bounds();

    // For each row, how far the inside cells run either way from the point's column, narrowed
    // by the rows between it and the point.
    struct Span { int row, left, right; };
    auto spans = [&](int step) {
        std::vector<Span> result;
        int left = 0, right = m_columns - 1;
        for (int r = row; r >= 0 && r < m_rows && cell(column, r); r += step) {
            int l = column, h = column;
            while (l > left && cell(l - 1, r)) --l;
            while (h < right && cell(h + 1, r)) ++h;
            left = l;
            right = h;
            result.push_back({r, left, right});
        }
        return result;
    };
    const std::vector<Span> up = spans(-1), down = spans(1);

    // How long a side can be beside another. Only the longer one gives way if the area is too large,
    // until they are equal.
    const float maxCells = maxArea / (kCell * kCell);
    auto limitBeside = [&](int other) { return std::max(1, int(std::max(std::sqrt(maxCells), maxCells / other))); };
    // Shrinks a range to a limit, keeping it as centred on the point as the range allows.
    auto clampRange = [](int low, int high, int at, int limit) {
        if (high - low + 1 <= limit) return std::pair{low, high};
        const int start = std::clamp(at - limit / 2, low, high - limit + 1);
        return std::pair{start, start + limit - 1};
    };
    Rectangle best;
    float bestScore = 0;
    for (const Span& u : up)
        for (const Span& d : down) {
            const int l = std::max(u.left, d.left), r = std::min(u.right, d.right);
            const auto [left, right] = clampRange(l, r, column, limitBeside(d.row - u.row + 1));
            const auto [top, bottom] = clampRange(u.row, d.row, row, limitBeside(right - left + 1));
            const float width = (right - left + 1) * kCell, depth = (bottom - top + 1) * kCell;
            const float centreX = m_left + left * kCell + width / 2, centreZ = m_top + top * kCell + depth / 2;
            // Many rectangles come close to the limit, so prefer the squarest of those, and then
            // the one that is best centred on the point.
            const float score = std::min(width * depth, 0.95f * maxArea) + 0.01f * std::min(width, depth) - 0.001f * std::hypot(centreX - x, centreZ - z);
            if (score > bestScore) {
                bestScore = score;
                best = {centreX, centreZ, width, depth};
            }
        }
    return best;
}
