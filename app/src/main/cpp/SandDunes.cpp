#include "SandDunes.h"
#include "SmoothNoise.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

namespace {
constexpr float kPi = 3.14159265f;
// Lengths are in samples.
constexpr float kUsualSand = 2.3f;     // average depth
constexpr float kSlab = 0.12f;         // depth of what the wind picks up at once
constexpr float kHop = 4;
constexpr float kShelter = 0.27f;      // slope of the edge of the shelter, about 15 degrees
constexpr float kHolds = 0.62f;        // steepest slope of dry sand, about 32 degrees
constexpr float kStaysOnSand = 0.6f, kStaysOnGround = 0.4f;  // chances after every hop
constexpr float kRestless = 14;         // degrees that every gust can differ from the wind
constexpr unsigned kWindTurns = 160;   // gusts between two directions
}

SandDunes::SandDunes(unsigned columns, unsigned rows, const Settings& settings, unsigned seed)
    : m_columns(int(columns)), m_rows(int(rows)), m_settings(settings), m_seed(seed), m_heights(size_t(columns) * rows), m_around(m_heights.size() * 8), m_shownBare(m_heights.size(), 0.0f) {
    std::seed_seq seeds{seed, 0xd04eu};
    std::mt19937 random(seeds);
    std::uniform_real_distribution<float> any(0.5f, 1.5f);
    for (float& height : m_heights) height = std::floor(any(random) * settings.sand * kUsualSand / kSlab) * kSlab;
    for (int i = 0; i < int(m_heights.size()); ++i)
        for (int k = 0; k < 8; ++k) {
            const int at = k < 4 ? k : k + 1;
            m_around[size_t(i) * 8 + k] = moved(i % m_columns, i / m_columns, {at % 3 - 1, at / 3 - 1});
        }
    // Samples only have 8 neighbours, which makes the dunes angular. Bending the result a little hides that.
    std::vector<float> shiftX(m_heights.size(), 0.0f), shiftY(shiftX);
    for (auto* shift : {&shiftX, &shiftY})
        for (float size : {30.0f, 13.0f}) addBumps(*shift, columns, rows, size, size * 0.16f, random);
    m_places.resize(m_heights.size());
    for (int i = 0; i < int(m_places.size()); ++i) {
        const float left = std::floor(shiftX[i]), low = std::floor(shiftY[i]), fx = shiftX[i] - left, fy = shiftY[i] - low;
        for (int k = 0; k < 4; ++k) {
            const int x = std::clamp(int(left) + (k & 1), 1 - m_columns, m_columns - 1), y = std::clamp(int(low) + (k >> 1), 1 - m_rows, m_rows - 1);
            m_places[i].at[k] = moved(i % m_columns, i / m_columns, {x, y});
            m_places[i].weights[k] = (k & 1 ? fx : 1 - fx) * (k & 2 ? fy : 1 - fy);
        }
    }
}

int SandDunes::moved(int x, int y, Offset by) const {
    x += by.x;
    y += by.y;
    x = x < 0 ? x + m_columns : x >= m_columns ? x - m_columns : x;
    y = y < 0 ? y + m_rows : y >= m_rows ? y - m_rows : y;
    return y * m_columns + x;
}

void SandDunes::aim(float degrees) {
    const float x = std::cos(degrees * kPi / 180), y = std::sin(degrees * kPi / 180);
    auto along = [&](float distance) {
        // Terrains can be narrower than the reach.
        return Offset{std::clamp(int(std::lround(x * distance)), 1 - m_columns, m_columns - 1), std::clamp(int(std::lround(y * distance)), 1 - m_rows, m_rows - 1)};
    };
    for (int i = 0; i < kReach; ++i) m_upwind[i] = along(-float(i + 1));
    m_hop = along(kHop);
}

bool SandDunes::sheltered(int x, int y) const {
    const float height = m_heights[size_t(y) * m_columns + x];
    for (int i = 0; i < kReach; ++i)
        if (m_heights[moved(x, y, m_upwind[i])] > height + kShelter * float(i + 1)) return true;
    return false;
}

// Takes some sand away. If that makes a slope too steep, the sand from above slides down instead.
void SandDunes::take(int i) {
    while (true) {
        int from = -1;
        float steepest = kHolds;
        for (int k = 0; k < 8; ++k) {
            const int to = m_around[size_t(i) * 8 + k];
            const float slope = (m_heights[to] - m_heights[i] + kSlab) * (k == 0 || k == 2 || k == 5 || k == 7 ? 0.7071f : 1);
            if (slope > steepest) { steepest = slope; from = to; }
        }
        if (from < 0) break;
        i = from;
    }
    m_heights[i] = std::max(m_heights[i] - kSlab, 0.0f);
}

void SandDunes::put(int i) {
    while (true) {
        int next = -1;
        float steepest = kHolds;
        for (int k = 0; k < 8; ++k) {
            const int to = m_around[size_t(i) * 8 + k];
            const float slope = (m_heights[i] + kSlab - m_heights[to]) * (k == 0 || k == 2 || k == 5 || k == 7 ? 0.7071f : 1);
            if (slope > steepest) { steepest = slope; next = to; }
        }
        if (next < 0) break;
        i = next;
    }
    m_heights[i] += kSlab;
}

void SandDunes::blow() {
    // Every gust has its own random numbers, so that the result only depends on how many there were.
    std::seed_seq seeds{m_seed, m_gusts, 0x3a4du};
    std::mt19937 random(seeds);
    auto chance = [&] { return float(random() >> 8) / float(1 << 24); };
    aim(m_settings.direction + (m_gusts / kWindTurns % 2 ? m_settings.swing : -m_settings.swing) + (chance() + chance() - 1) * kRestless);
    const unsigned count = unsigned(m_heights.size()) / 8;
    for (unsigned n = 0; n < count; ++n) {
        int i = int(random() % unsigned(m_heights.size()));
        if (m_heights[i] < kSlab * 0.5f || sheltered(i % m_columns, i / m_columns)) continue;
        take(i);
        for (int hops = 0; hops < 50; ++hops) {
            i = moved(i % m_columns, i / m_columns, m_hop);
            if (chance() < (m_heights[i] > kSlab * 0.5f ? kStaysOnSand : kStaysOnGround) || sheltered(i % m_columns, i / m_columns)) break;
        }
        put(i);
    }
    ++m_gusts;
}

// Bends the dunes, and smooths out the single slabs.
void SandDunes::describe() {
    const size_t samples = m_heights.size();
    m_partly.resize(samples);
    m_result.resize(samples);
    for (size_t i = 0; i < samples; ++i) {
        const Place& p = m_places[i];
        m_result[i] = m_heights[p.at[0]] * p.weights[0] + m_heights[p.at[1]] * p.weights[1] + m_heights[p.at[2]] * p.weights[2] + m_heights[p.at[3]] * p.weights[3];
    }
    for (int pass = 0; pass < 2; ++pass) {
        std::swap(m_partly, m_result);
        for (size_t i = 0; i < samples; ++i) {
            const int* n = &m_around[i * 8];
            const float* h = m_partly.data();
            m_result[i] = h[i] * 0.25f + (h[n[1]] + h[n[3]] + h[n[4]] + h[n[6]]) * 0.125f + (h[n[0]] + h[n[2]] + h[n[5]] + h[n[7]]) * 0.0625f;
        }
    }
    m_resultBare.resize(samples);
    for (size_t i = 0; i < samples; ++i) m_resultBare[i] = std::clamp(1 - m_result[i] / 0.6f, 0.0f, 1.0f);
}

bool SandDunes::update(std::vector<float>& heights, float scale, unsigned gusts) {
    bool changed = false;
    if (m_job.valid()) {
        if (m_job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        m_job.get();
        for (size_t i = 0; i < heights.size(); ++i) heights[i] = m_result[i] * scale;
        std::swap(m_shownBare, m_resultBare);
        m_shownGusts = m_gusts;
        changed = true;
    }
    if (gusts > 0) {
        m_startedGusts += gusts;
        m_job = std::async(std::launch::async, [this, gusts] {
            for (unsigned i = 0; i < gusts && !m_stop; ++i) blow();
            describe();
        });
    }
    return changed;
}
