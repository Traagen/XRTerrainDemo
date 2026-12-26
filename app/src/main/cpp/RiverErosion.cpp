#include "RiverErosion.h"
#include "SmoothNoise.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kStep = 1.0f / RiverErosion::kUsualSteps;  // of the usual time
constexpr float kUplift = 2.5f, kCutting = 14;  // for each usual time. Together they give about the usual height
constexpr float kLeastUplift = 0.15f;  // of the most
constexpr float kRoughStart = 0.004f;  // height of the first bumps, which decide where rivers begin
constexpr float kJitter = 0.35f;       // cells
constexpr float kLeastFall = 1e-5f;    // so that lakes that fill up still drain
constexpr float kBrook = 0.0006f;      // land that a river needs, as a part of a square. Less gives most of its shape to the slopes
constexpr float kLargeRiver = 0.05f;   // as above
constexpr float kBanks = 0.25f;        // part of a bank that the largest rivers take in every step
constexpr float kCreep = 0.0008f;      // how fast soil spreads down the slopes, in squares for each usual time

// The 8 samples around one, row by row.
int neighbour(int k, int columns) {
    const int at = k < 4 ? k : k + 1;
    return (at / 3 - 1) * columns + at % 3 - 1;
}
}

RiverErosion::RiverErosion(unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings, unsigned seed)
    : m_columns(columns), m_rows(rows), m_settings(settings), m_heights(size_t(columns) * rows, 0.0f), m_uplift(m_heights), m_softness(m_heights),
      m_distances(m_heights.size() * 8), m_level(m_heights), m_area(m_heights), m_along(m_heights), m_next(m_heights.size()), m_shownWater(m_heights) {
    const float side = std::min(width, depth), cellX = width / side / (columns - 1), cellY = depth / side / (rows - 1);
    m_cellArea = cellX * cellY;
    m_steepest = std::tan(settings.steepest * kPi / 180) * side / unit;
    std::seed_seq seeds{seed, 0x51e4u};
    std::mt19937 random(seeds);
    std::uniform_real_distribution<float> any(-1, 1);
    std::vector<std::pair<float, float>> places(m_heights.size());
    // Mountains rise in a few places, with lower land between them.
    const float across = float(std::min(columns, rows) - 1);
    for (float size : {0.55f, 0.27f}) addBumps(m_uplift, columns, rows, across * size, size / 0.55f, random);
    for (float size : {0.2f, 0.1f, 0.05f}) addBumps(m_softness, columns, rows, across * size, 0.8f, random);
    for (unsigned y = 0; y < rows; ++y)
        for (unsigned x = 0; x < columns; ++x) {
            const size_t i = size_t(y) * columns + x;
            const float high = std::clamp(m_uplift[i] * 0.8f + 0.5f, 0.0f, 1.0f);
            m_uplift[i] = kLeastUplift + (1 - kLeastUplift) * high * high * (3 - 2 * high);
            m_softness[i] = std::exp(m_softness[i] * settings.hardness * 1.5f);
            // Water can only go to one of 8 neighbours. Rivers would follow those directions if the samples were evenly spaced.
            const float shiftX = any(random) * kJitter, shiftY = any(random) * kJitter;
            places[i] = {(x + shiftX) * cellX, (y + shiftY) * cellY};
            const float bump = any(random);
            if (x > 0 && y > 0 && x + 1 < columns && y + 1 < rows) m_heights[i] = (1 + bump) * kRoughStart;
        }
    for (int i = 0; i < int(places.size()); ++i)
        for (int k = 0; k < 8; ++k) {
            const int to = std::clamp(i + neighbour(k, int(columns)), 0, int(places.size()) - 1);
            m_distances[size_t(i) * 8 + k] = std::hypot(places[i].first - places[to].first, places[i].second - places[to].second);
        }
}

// Raises the water from the border inwards, always from the lowest place, so that everything can drain over the lowest edge
// around it (priority-flood). Then every sample drains to its steepest neighbour.
void RiverErosion::findRivers() {
    const int w = int(m_columns), h = int(m_rows);
    std::fill(m_next.begin(), m_next.end(), -2);
    m_order.clear();
    m_open.clear();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; x += y == 0 || y == h - 1 ? 1 : w - 1) {
            const int i = y * w + x;
            m_level[i] = 0;
            m_next[i] = -1;
            m_open.push_back({0.0f, i});
        }
    const std::greater<> later;
    std::make_heap(m_open.begin(), m_open.end(), later);
    int around[8];
    for (int k = 0; k < 8; ++k) around[k] = neighbour(k, w);
    while (!m_open.empty()) {
        std::pop_heap(m_open.begin(), m_open.end(), later);
        const int i = m_open.back().second;
        m_open.pop_back();
        m_order.push_back(i);
        const int column = i % w, row = i / w;
        const bool edge = column == 0 || row == 0 || column == w - 1 || row == h - 1;
        float steepest = 0;
        for (int k = 0; k < 8; ++k) {
            const int to = i + around[k];
            // On the border, some of these are outside or on the other side.
            if (edge && (to < 0 || to >= w * h || std::abs(to % w - column) > 1)) continue;
            if (m_next[to] == -2) {
                m_next[to] = i;
                m_along[to] = m_distances[size_t(i) * 8 + k];
                m_level[to] = std::max(m_heights[to], m_level[i] + kLeastFall);
                m_open.push_back({m_level[to], to});
                std::push_heap(m_open.begin(), m_open.end(), later);
            } else if (!edge && m_level[to] < m_level[i]) {  // so its turn has been already
                const float slope = (m_level[i] - m_level[to]) / m_distances[size_t(i) * 8 + k];
                if (slope > steepest) {
                    steepest = slope;
                    m_next[i] = to;
                    m_along[i] = m_distances[size_t(i) * 8 + k];
                }
            }
        }
    }
}

void RiverErosion::step() {
    findRivers();
    std::fill(m_area.begin(), m_area.end(), m_cellArea);
    for (auto at = m_order.rbegin(); at != m_order.rend(); ++at)
        if (m_next[*at] >= 0) m_area[m_next[*at]] += m_area[*at];
    // From the border upstream, every sample knows the new height of the next one, which allows large steps
    // (Braun and Willett, 2013).
    for (int i : m_order) {
        const int next = m_next[i];
        if (next < 0) continue;
        const float distance = m_along[i];
        const float cut = kCutting * kStep * m_settings.rivers * m_softness[i] * (m_area[i] / std::sqrt(m_area[i] + kBrook)) / distance;
        const float raised = m_heights[i] + kUplift * kStep * m_settings.uplift * m_uplift[i], below = m_heights[next];
        const float height = raised > below ? (raised + cut * below) / (1 + cut) : below + kLeastFall;  // lakes fill up with mud
        m_heights[i] = std::min(height, below + m_steepest * distance);
    }
    wearBanks();
    creep();
    ++m_steps;
}

// Large rivers move from side to side, which makes flat valley floors.
void RiverErosion::wearBanks() {
    const int w = int(m_columns), h = int(m_rows);
    for (int y = 1; y + 1 < h; ++y)
        for (int x = 1; x + 1 < w; ++x) {
            const int i = y * w + x;
            const float part = std::min(m_area[i] / kLargeRiver, 1.0f);
            if (part < 0.02f) continue;
            const float taken = std::min(kBanks * m_settings.valleys * std::sqrt(part), 0.9f);
            for (int k = 0; k < 8; ++k) {
                float& bank = m_heights[i + neighbour(k, w)];
                if (bank > m_heights[i]) bank -= (bank - m_heights[i]) * taken;
            }
        }
}

void RiverErosion::creep() {
    const int w = int(m_columns), h = int(m_rows);
    const float part = std::min(kCreep * kStep / m_cellArea, 0.2f);
    m_moved = m_heights;
    for (int y = 1; y + 1 < h; ++y)
        for (int i = y * w + 1; i < y * w + w - 1; ++i)
            m_heights[i] += (m_moved[i - 1] + m_moved[i + 1] + m_moved[i - w] + m_moved[i + w] - 4 * m_moved[i]) * part;
}

bool RiverErosion::update(std::vector<float>& heights, float scale, unsigned steps, unsigned stepsAtOnce) {
    bool changed = false;
    if (m_job.valid()) {
        if (m_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        m_job.get();
        for (size_t i = 0; i < heights.size(); ++i) heights[i] = m_result[i] * scale;
        std::swap(m_shownWater, m_resultWater);
        m_shownSteps = m_steps;
        changed = true;
    }
    if (m_shownSteps < steps) {
        const unsigned count = std::min(stepsAtOnce, steps - m_shownSteps);
        m_startedSteps += count;
        m_job = std::async(std::launch::async, [this, count] {
            for (unsigned i = 0; i < count && !m_stop; ++i) step();
            m_result = m_heights;
            m_resultWater.resize(m_area.size());
            // From a brook to a river that drains a tenth of a square.
            for (size_t i = 0; i < m_area.size(); ++i) m_resultWater[i] = std::clamp(std::log10(m_area[i] / 0.001f) / 2, 0.0f, 1.0f);
        });
    }
    return changed;
}
