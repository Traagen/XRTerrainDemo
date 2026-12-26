#include "Surface.h"
#include <algorithm>
#include <cmath>
#include <utility>

Surface::Surface(const XrPosef& pose, float left, float top, int columns, int rows, std::vector<bool> cells)
    : m_pose(pose), m_left(left), m_top(top), m_columns(columns), m_rows(rows), m_cells(std::move(cells)) {
    findEdges();
}

float Surface::area() const { return std::count(m_cells.begin(), m_cells.end(), true) * kCell * kCell; }

bool Surface::contains(float x, float z) const {
    return cell(int(std::floor((x - m_left) / kCell)), int(std::floor((z - m_top) / kCell)));
}

// Collects the sides between inside and outside cells, joining neighbours into longer lines.
void Surface::findEdges() {
    auto scan = [&](int lines, int length, auto differs, auto point) {
        for (int line = 0; line <= lines; ++line)
            for (int i = 0; i < length; ++i) {
                if (!differs(line, i)) continue;
                const int start = i;
                while (i < length && differs(line, i)) ++i;
                m_edges.push_back({point(line, start), point(line, i)});
            }
    };
    scan(m_rows, m_columns, [&](int r, int c) { return cell(c, r - 1) != cell(c, r); },
         [&](int r, int c) { return XrVector2f{m_left + c * kCell, m_top + r * kCell}; });
    scan(m_columns, m_rows, [&](int c, int r) { return cell(c - 1, r) != cell(c, r); },
         [&](int c, int r) { return XrVector2f{m_left + c * kCell, m_top + r * kCell}; });
}

Surface::Rectangle Surface::fitRectangle(float x, float z, float maxSize) const {
    const int column = int(std::floor((x - m_left) / kCell)), row = int(std::floor((z - m_top) / kCell));
    if (!cell(column, row)) return {};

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

    const int limit = std::max(1, int(maxSize / kCell));
    // Shrinks a range to the limit, keeping it as centred on the point as the range allows.
    auto clampRange = [&](int low, int high, int at) {
        if (high - low + 1 <= limit) return std::pair{low, high};
        const int start = std::clamp(at - limit / 2, low, high - limit + 1);
        return std::pair{start, start + limit - 1};
    };
    Rectangle best;
    for (const Span& u : up)
        for (const Span& d : down) {
            const auto [left, right] = clampRange(std::max(u.left, d.left), std::min(u.right, d.right), column);
            const auto [top, bottom] = clampRange(u.row, d.row, row);
            const float width = (right - left + 1) * kCell, depth = (bottom - top + 1) * kCell;
            if (width * depth > best.width * best.depth)
                best = {m_left + left * kCell + width / 2, m_top + top * kCell + depth / 2, width, depth};
        }
    return best;
}
