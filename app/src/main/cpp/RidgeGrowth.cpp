#include "RidgeGrowth.h"
#include "SmoothNoise.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace {
// Lengths are in shorter sides, and heights in the usual height of the highest peak.
constexpr float kStep = 0.0075f;       // length of one piece of a ridge
constexpr float kSpacing = 0.13f;      // between the first ridges
constexpr float kCloser = 0.55f;       // spacing of each round of points compared to the one before
constexpr float kMargin = 0.05f;       // without points along the border
constexpr float kReached = 0.7f;       // parts of the spacing
constexpr float kFullLength = 0.75f;   // of the ridges below a summit of the usual height
constexpr float kDescent = 0.5f;      // below 1, ridges stay high at first
constexpr float kSlope = 0.8f;        // height for each length
constexpr float kConcave = 1.2f;       // how much gentler slopes get towards the valley
constexpr float kSaddles = 0.16f;      // how deep the dips along a ridge are
constexpr float kNowhere = -1e9f;

float distance(float x, float y) { return std::sqrt(x * x + y * y); }
}

RidgeGrowth::RidgeGrowth(unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings, unsigned seed)
    : m_columns(int(columns)), m_rows(int(rows)), m_settings(settings), m_land(size_t(columns) * rows, 0.0f), m_bend(m_land), m_slopes(m_land), m_places(m_land.size()), m_source(m_land.size()) {
    const float side = std::min(width, depth);
    m_width = width / side;
    m_depth = depth / side;
    m_cellX = m_width / (columns - 1);
    m_cellY = m_depth / (rows - 1);
    m_unit = unit / side;
    std::seed_seq seeds{seed, 0x5bacu};
    m_random.seed(seeds);
    const float across = float(std::min(columns, rows) - 1);
    auto bumps = [&](std::vector<float>& grid, float size, float strength) { addBumps(grid, columns, rows, across * size, strength, m_random); };
    bumps(m_land, 0.45f, 0.7f);
    bumps(m_land, 0.2f, 0.35f);
    bumps(m_bend, 0.14f, 1);
    bumps(m_bend, 0.06f, 0.5f);
    bumps(m_slopes, 0.08f, 0.5f);
    bumps(m_slopes, 0.03f, 0.5f);
    std::vector<float> bendX(m_land.size(), 0.0f), bendY(bendX);
    for (auto* grid : {&bendX, &bendY}) {
        bumps(*grid, 0.07f, 0.006f);
        bumps(*grid, 0.03f, 0.005f);
    }
    for (int y = 0; y < m_rows; ++y)
        for (int x = 0; x < m_columns; ++x) {
            const size_t i = size_t(y) * m_columns + x;
            m_places[i] = {x * m_cellX + bendX[i], y * m_cellY + bendY[i]};
        }

    // The part of the land with the highest values gets the mountains.
    std::vector<float> sorted = m_land;
    const size_t limit = std::min(size_t((1 - settings.cover) * float(sorted.size())), sorted.size() - 1);
    std::nth_element(sorted.begin(), sorted.begin() + ptrdiff_t(limit), sorted.end());
    for (float& land : m_land) land -= sorted[limit];

    // Summits go where there is most room.
    std::uniform_real_distribution<float> any(0, 1);
    for (unsigned k = 0; k < std::max(settings.summits, 1u); ++k) {
        Point best{m_width / 2, m_depth / 2};
        float most = kNowhere;
        for (int i = 0; i < 40; ++i) {
            const Point p{any(m_random) * m_width, any(m_random) * m_depth};
            if (!suits(p)) continue;
            float room = std::min({p.x, m_width - p.x, p.y, m_depth - p.y}) * 1.5f;
            for (const Node& n : m_nodes) room = std::min(room, distance(n.place.x - p.x, n.place.y - p.y));
            room *= 0.6f + 0.4f * any(m_random);
            if (room > most) { most = room; best = p; }
        }
        m_nodes.push_back({best, -1});
    }
    m_reached = kSpacing * settings.spacing;
    scatter();
}

bool RidgeGrowth::suits(Point p) const {
    if (p.x < kMargin || p.y < kMargin || p.x > m_width - kMargin || p.y > m_depth - kMargin) return false;
    return m_land[size_t(p.y / m_cellY + 0.5f) * m_columns + size_t(p.x / m_cellX + 0.5f)] >= 0;
}

// Scatters points that are a certain distance from each other and from all ridges.
void RidgeGrowth::scatter() {
    const float room = m_reached;
    const int across = int(m_width / room) + 3, along = int(m_depth / room) + 3;
    std::vector<std::vector<Point>> taken(size_t(across) * along);
    auto box = [&](Point p) { return (int(p.y / room) + 1) * across + int(p.x / room) + 1; };
    // Ridges can wander a little outside.
    auto inside = [&](Point p) { return Point{std::clamp(p.x, 0.0f, m_width), std::clamp(p.y, 0.0f, m_depth)}; };
    for (const Node& n : m_nodes) taken[box(inside(n.place))].push_back(n.place);
    std::uniform_real_distribution<float> any(0, 1);
    const int tries = int(12 * m_width * m_depth / (room * room));
    m_targets.clear();
    for (int i = 0; i < tries; ++i) {
        const Point p{any(m_random) * m_width, any(m_random) * m_depth};
        if (!suits(p)) continue;
        bool free = true;
        for (int y = -1; y <= 1 && free; ++y)
            for (int x = -1; x <= 1 && free; ++x)
                for (const Point& other : taken[box(p) + y * across + x])
                    if (distance(other.x - p.x, other.y - p.y) < room) { free = false; break; }
        if (!free) continue;
        taken[box(p)].push_back(p);
        m_targets.push_back({p, -1, 1e9f});
    }
    m_known = 0;
}

bool RidgeGrowth::grow() {
    if (m_done) return false;
    for (Target& t : m_targets)
        for (size_t n = m_known; n < m_nodes.size(); ++n) {
            const float away = distance(m_nodes[n].place.x - t.place.x, m_nodes[n].place.y - t.place.y);
            if (away < t.distance) { t.distance = away; t.nearest = int(n); }
        }
    m_known = m_nodes.size();
    std::erase_if(m_targets, [&](const Target& t) { return t.distance < m_reached * kReached; });
    std::sort(m_targets.begin(), m_targets.end(), [](const Target& a, const Target& b) { return a.nearest != b.nearest ? a.nearest < b.nearest : a.distance < b.distance; });

    std::uniform_real_distribution<float> any(-1, 1);
    for (size_t first = 0, last; first < m_targets.size(); first = last) {
        // Every ridge that is nearest to some targets grows in their average direction.
        const int from = m_targets[first].nearest;
        const Point start = m_nodes[from].place;
        float x = 0, y = 0;
        for (last = first; last < m_targets.size() && m_targets[last].nearest == from; ++last) {
            const Target& t = m_targets[last];
            x += (t.place.x - start.x) / t.distance;
            y += (t.place.y - start.y) / t.distance;
        }
        float angle = std::atan2(y, x);
        const size_t at = size_t(std::clamp(int(start.y / m_cellY), 0, m_rows - 1)) * m_columns + size_t(std::clamp(int(start.x / m_cellX), 0, m_columns - 1));
        angle += m_settings.winding * (1.3f * m_bend[at] + 0.5f * any(m_random));
        const Point next{start.x + std::cos(angle) * kStep, start.y + std::sin(angle) * kStep};
        // Targets on opposite sides can hold a ridge in place. Then it goes to the nearest one, which can't happen twice.
        bool stuck = false;
        for (size_t n = size_t(from) + 1; n < m_nodes.size() && !stuck; ++n)
            stuck = m_nodes[n].parent == from && distance(m_nodes[n].place.x - next.x, m_nodes[n].place.y - next.y) < kStep * 0.7f;
        if (stuck) m_targets[first].distance = 0;
        else m_nodes.push_back({next, from});
    }
    std::erase_if(m_targets, [](const Target& t) { return t.distance == 0; });
    if (!m_targets.empty()) return true;
    if (++m_round > m_settings.rounds) {
        m_done = true;
        return false;
    }
    m_reached *= kCloser;
    scatter();
    return true;
}

float RidgeGrowth::heightFrom(int node, float x, float y, float slope) const {
    const Node& n = m_nodes[node];
    if (n.parent < 0) return n.height - slope * distance(x - n.place.x, y - n.place.y);
    // To the nearest point on the piece between the node and its parent.
    const Node& p = m_nodes[n.parent];
    const float dx = p.place.x - n.place.x, dy = p.place.y - n.place.y;
    const float along = std::clamp(((x - n.place.x) * dx + (y - n.place.y) * dy) / (dx * dx + dy * dy), 0.0f, 1.0f);
    return n.height + (p.height - n.height) * along - slope * distance(x - n.place.x - dx * along, y - n.place.y - dy * along);
}

void RidgeGrowth::shape() {
    // How far it is to the furthest end beyond every node, from the ends back to the summits.
    for (Node& n : m_nodes) n.length = 0;
    for (size_t i = m_nodes.size(); i-- > 0;)
        if (m_nodes[i].parent >= 0) m_nodes[m_nodes[i].parent].length = std::max(m_nodes[m_nodes[i].parent].length, m_nodes[i].length + kStep);
    // Then the heights, from the summits to the ends.
    for (Node& n : m_nodes) {
        if (n.parent < 0) n.height = std::pow(std::min(n.length / kFullLength, 1.6f), 0.6f);
        else n.height = m_nodes[n.parent].height * std::pow(n.length / (n.length + kStep), kDescent);
    }
    for (Node& n : m_nodes) {
        const size_t at = size_t(std::clamp(int(n.place.y / m_cellY), 0, m_rows - 1)) * m_columns + size_t(std::clamp(int(n.place.x / m_cellX), 0, m_columns - 1));
        n.bump = n.height * (1 + (n.parent < 0 ? 0 : kSaddles * (m_slopes[at] - 0.5f)));
    }
    for (Node& n : m_nodes) std::swap(n.height, n.bump);

    // Every sample takes the highest of the slopes that reach it. Neighbours usually share the ridge that they belong to, so
    // the ridges spread from sample to sample, across the grid and back.
    const float usual = kSlope * m_settings.steepness / m_unit;
    m_result.assign(m_land.size(), 0.0f);
    std::fill(m_source.begin(), m_source.end(), -1);
    auto offer = [&](size_t i, int node) {
        if (node < 0 || node == m_source[i]) return;
        const float height = heightFrom(node, m_places[i].x, m_places[i].y, usual * (1 + 0.22f * m_slopes[i]));
        if (height > m_result[i]) { m_result[i] = height; m_source[i] = node; }
    };
    for (size_t n = 0; n < m_nodes.size(); ++n) {
        const int x = int(m_nodes[n].place.x / m_cellX), y = int(m_nodes[n].place.y / m_cellY);
        for (int cy = std::max(y - 2, 0); cy <= std::min(y + 3, m_rows - 1); ++cy)
            for (int cx = std::max(x - 2, 0); cx <= std::min(x + 3, m_columns - 1); ++cx) offer(size_t(cy) * m_columns + cx, int(n));
    }
    const int w = m_columns;
    for (int pass = 0; pass < 2; ++pass) {
        for (int y = 1; y < m_rows; ++y) {
            for (int i = y * w + 1; i < y * w + w - 1; ++i)
                for (int from : {i - 1, i - w - 1, i - w, i - w + 1}) offer(size_t(i), m_source[from]);
            for (int i = y * w + w - 2; i > y * w; --i) offer(size_t(i), m_source[i + 1]);
        }
        for (int y = m_rows - 2; y >= 0; --y) {
            for (int i = y * w + w - 2; i > y * w; --i)
                for (int from : {i + 1, i + w - 1, i + w, i + w + 1}) offer(size_t(i), m_source[from]);
            for (int i = y * w + 1; i < y * w + w - 1; ++i) offer(size_t(i), m_source[i - 1]);
        }
    }
    for (size_t i = 0; i < m_result.size(); ++i) m_result[i] = std::pow(m_result[i], kConcave) + 0.02f * std::max(1 + m_slopes[i], 0.0f);
    // Crests aren't quite as sharp as folded paper.
    m_moved = m_result;
    for (int y = 1; y + 1 < m_rows; ++y)
        for (int i = y * w + 1; i < y * w + w - 1; ++i)
            m_result[i] = m_moved[i] * 0.5f + (m_moved[i - 1] + m_moved[i + 1] + m_moved[i - w] + m_moved[i + w]) * 0.125f;
}

bool RidgeGrowth::update(std::vector<float>& heights, float scale, unsigned stepsAtOnce) {
    bool changed = false;
    if (m_job.valid()) {
        if (m_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        m_job.get();
        for (size_t i = 0; i < heights.size(); ++i) heights[i] = m_result[i] * scale;
        m_finished = m_done;
        changed = true;
    }
    if (!m_finished)
        m_job = std::async(std::launch::async, [this, stepsAtOnce] {
            for (unsigned i = 0; i < stepsAtOnce && !m_stop && grow(); ++i) {}
            shape();
        });
    return changed;
}
