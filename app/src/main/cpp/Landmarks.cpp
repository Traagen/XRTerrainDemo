#include "Landmarks.h"
#include "SmoothNoise.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kPi = 3.14159265f;
// Lengths are in shorter sides, heights in the usual height of the highest peak, and times in steps.
constexpr float kVolcanoRadius = 0.36f, kVolcanoHeight = 1.15f;
constexpr float kConcave = 2.4f;        // how much steeper volcanoes get towards the top
constexpr unsigned kRaising = 70, kErupting = 220, kCooling = 40, kImpact = 14;
constexpr int kVents = 5;               // for the usual amount of lava
constexpr float kSupply = 0.06f; // height of lava from every vent in a step, for a sample of kUsualCell
constexpr float kLake = 1.0f;            // compared to the vents, for a mouth of usual size
constexpr float kUsualCell = 1.0f / 150;
constexpr float kYield = 0.010f; // how much higher lava has to be than its neighbour to move
constexpr float kSticks = 0.010f;      // height of the lava that stays behind
constexpr float kRunny = 0.22f;         // part of the difference that moves in a step, at most
constexpr float kCools = 0.0024f;
constexpr float kSmallCrater = 0.028f, kLargeCrater = 0.12f;
constexpr float kCraterDepth = 0.42f;   // for each radius, below the rim
constexpr float kRim = 0.15f;

uint32_t toByte(float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); }
float smooth(float t) { t = std::clamp(t, 0.0f, 1.0f); return t * t * (3 - 2 * t); }

// The larger of two values, with a round transition.
float larger(float a, float b, float round) {
    const float h = std::max(round - std::abs(a - b), 0.0f) / round;
    return std::max(a, b) + h * h * round * 0.25f;
}
}

Landmarks::Landmarks(std::vector<float> heights, unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings, unsigned seed)
    : m_columns(int(columns)), m_rows(int(rows)), m_settings(settings), m_volcanoes(unsigned(settings.volcanoes)), m_craters(unsigned(settings.craters)), m_bumps(heights.size(), 0.0f), m_ground(std::move(heights)),
      m_lava(m_ground.size(), 0.0f), m_heat(m_lava), m_ash(m_lava), m_stones(m_lava), m_ashBefore(m_lava), m_stonesBefore(m_lava), m_lavaBefore(m_lava), m_moved(m_lava), m_movedHeat(m_lava) {
    const float side = std::min(width, depth);
    m_width = width / side;
    m_depth = depth / side;
    m_cellX = m_width / (columns - 1);
    m_cellY = m_depth / (rows - 1);
    m_unit = unit / side;
    std::seed_seq seeds{seed, 0x701cau};
    m_random.seed(seeds);
    const float across = float(std::min(columns, rows) - 1);
    float strength = 0.5f;
    for (float size : {0.16f, 0.08f, 0.04f}) {
        addBumps(m_bumps, columns, rows, across * size, strength, m_random);
        strength /= 2;
    }
}

// Looks for room between the others, in a few places.
Landmarks::Place Landmarks::choosePlace(float radius, float margin) {
    std::uniform_real_distribution<float> any(0, 1);
    Place best{};
    float most = -1e9f;
    const float edgeX = std::min(margin, m_width / 2), edgeY = std::min(margin, m_depth / 2);
    for (int i = 0; i < 12; ++i) {
        const float x = edgeX + any(m_random) * (m_width - 2 * edgeX), y = edgeY + any(m_random) * (m_depth - 2 * edgeY);
        float room = 0.3f * any(m_random);
        for (const Place& p : m_places) room = std::min(room, std::hypot(p.x - x, p.y - y) - p.radius - radius);
        if (room > most) { most = room; best = {x, y, radius}; }
    }
    m_places.push_back(best);
    return best;
}

float Landmarks::progress() const {
    // Volcanoes take much longer than craters.
    const unsigned volcano = kRaising + (m_settings.lava > 0 ? kErupting + kCooling : 0), volcanoes = std::min(m_landmark, m_volcanoes);
    return float(volcanoes * volcano + (m_landmark - volcanoes) * kImpact + m_step) / float(m_volcanoes * volcano + m_craters * kImpact);
}

bool Landmarks::step() {
    if (finished()) return false;
    const bool volcano = m_landmark < m_volcanoes;
    if (m_step == 0) {
        m_before = m_ground;
        m_ashBefore = m_ash;
        m_stonesBefore = m_stones;
        m_lavaBefore = m_lava;
        if (volcano) beginVolcano();
        else beginCrater();
    }
    ++m_step;
    unsigned length = kImpact;
    if (volcano) {
        length = kRaising + (m_vents.empty() ? 0 : kErupting + kCooling);
        if (m_step <= kRaising) raise(float(m_step) / kRaising);
        else erupt();
    } else {
        dig(float(m_step) / kImpact);
    }
    if (m_step >= length) {
        m_step = 0;
        ++m_landmark;
    }
    return !finished();
}

void Landmarks::beginVolcano() {
    std::uniform_real_distribution<float> any(0, 1);
    const float size = m_settings.volcanoSize * (m_landmark == 0 ? 1.0f : 0.55f + 0.35f * any(m_random));
    m_place = choosePlace(kVolcanoRadius * size, m_landmark == 0 ? 0.42f : 0.3f);
    m_height = kVolcanoHeight * size;
    // Some have lost their top in a large eruption.
    m_mouth = m_place.radius * (any(m_random) < 0.3f ? 0.22f : 0.11f);
    float sum = 0;
    int count = 0;
    for (int y = 0; y < m_rows; ++y)
        for (int x = 0; x < m_columns; ++x)
            if (std::hypot(x * m_cellX - m_place.x, y * m_cellY - m_place.y) < m_place.radius * 0.5f) { sum += m_before[size_t(y) * m_columns + x]; ++count; }
    m_base = 0.6f * sum / float(std::max(count, 1));
    m_vents.clear();
    m_lake = int(std::lround(m_place.y / m_cellY)) * m_columns + int(std::lround(m_place.x / m_cellX));
    const int vents = int(std::lround(kVents * m_settings.lava));
    const float first = any(m_random) * 2 * kPi;
    for (int i = 0; i < vents; ++i) {
        // Most of them break out at the rim, and some lower down.
        const float angle = first + (float(i) + 0.6f * any(m_random)) * 2.4f, away = m_mouth * (any(m_random) < 0.7f ? 1.15f : 2.2f);
        const int x = std::clamp(int(std::lround((m_place.x + std::cos(angle) * away) / m_cellX)), 1, m_columns - 2);
        const int y = std::clamp(int(std::lround((m_place.y + std::sin(angle) * away) / m_cellY)), 1, m_rows - 2);
        m_vents.push_back(y * m_columns + x);
    }
}

void Landmarks::raise(float part) {
    const float radius = m_place.radius * (0.35f + 0.65f * std::sqrt(part)), height = m_height * smooth(part), foot = std::exp(-kConcave);
    for (int y = 0; y < m_rows; ++y)
        for (int x = 0; x < m_columns; ++x) {
            const size_t i = size_t(y) * m_columns + x;
            const float dx = x * m_cellX - m_place.x, dy = y * m_cellY - m_place.y, away = std::hypot(dx, dy);
            if (away > m_place.radius * 1.5f) continue;
            // Ridges run down from the top, and the circles aren't quite round.
            const float angle = std::atan2(dy, dx), middle = smooth(away / (m_mouth * 2)) * std::max(1 - away / radius, 0.0f);
            const float ridges = std::sin(angle * 9 + m_bumps[i] * 4 + m_place.x * 40) * 0.6f + std::sin(angle * 17 + m_bumps[i] * 7) * 0.4f;
            const float r = away / radius * (1 + 0.22f * m_bumps[i]);
            auto cone = [&](float q) { return height * (std::exp(-kConcave * q) - foot) / (1 - foot); };
            float top = cone(r);
            const float mouth = m_mouth / radius * (1 + 0.3f * m_bumps[i]);
            if (r < mouth) {
                // A bowl with a flat bottom, below a sharp rim.
                const float rim = cone(mouth), deep = std::min(height * 0.16f, m_mouth * 0.75f / m_unit);
                top = rim - deep * (1 - smooth((r / mouth - 0.35f) / 0.65f));
            }
            top += height * 0.05f * ridges * middle + height * 0.03f * m_bumps[i] * smooth(1.2f - r);
            const float ground = m_before[i];
            m_ground[i] = r < 1.4f ? larger(ground, m_base * std::min(part * 2, 1.0f) * smooth((1.4f - r) / 0.8f) + top, 0.06f * part) : ground;
            m_ash[i] = std::max(m_ashBefore[i], part * smooth((1.0f - r + 0.5f * m_bumps[i]) / 0.75f));
            const float buried = smooth((m_ground[i] - ground) / 0.03f);
            m_stones[i] = m_stonesBefore[i] * (1 - buried);
            if (buried > 0.5f) { m_lava[i] = 0; m_heat[i] = 0; }
        }
}

// Lava runs to lower places, but only where it is thick or steep enough. That makes tongues, which build their own banks as they cool.
void Landmarks::erupt() {
    const unsigned time = m_step - kRaising;
    const int w = m_columns;
    const float cell = std::sqrt(m_cellX * m_cellY), dense = cell / kUsualCell;
    // The mouth fills up a little too.
    if (time <= kErupting / 3) {
        m_lava[m_lake] += kSupply * kLake / (dense * dense) * (m_mouth * m_mouth) / 0.0016f;
        m_heat[m_lake] = 1;
    }
    if (time <= kErupting)
        for (size_t k = 0; k < m_vents.size(); ++k) {
            // One after another, with some overlap.
            const float start = float(k) / float(m_vents.size()) * 0.6f * kErupting;
            if (float(time) < start || float(time) > start + 0.4f * kErupting) continue;
            const int i = m_vents[k];
            m_lava[i] += kSupply / (dense * dense);
            m_heat[i] = 1;
        }
    std::fill(m_moved.begin(), m_moved.end(), 0.0f);
    std::fill(m_movedHeat.begin(), m_movedHeat.end(), 0.0f);
    const int around[] = {-w - 1, -w, -w + 1, -1, 1, w - 1, w, w + 1};
    for (int y = 1; y + 1 < m_rows; ++y)
        for (int i = y * w + 1; i < y * w + w - 1; ++i) {
            if (m_lava[i] <= 1e-5f || m_heat[i] <= 0.02f) continue;
            const float surface = m_ground[i] + m_lava[i], yield = kYield * dense * (0.35f + 1.2f * (1 - m_heat[i])) * (1 + 0.6f * m_bumps[i]);
            float parts[8], sum = 0;
            for (int k = 0; k < 8; ++k) {
                const int to = i + around[k];
                const float distance = k == 0 || k == 2 || k == 5 || k == 7 ? 1.414f : 1;
                parts[k] = std::max((surface - m_ground[to] - m_lava[to]) / distance - yield, 0.0f);
                sum += parts[k];
            }
            if (sum <= 0) continue;
            const float out = std::min(sum * kRunny, std::max(m_lava[i] - kSticks * (1 + 0.5f * m_bumps[i]), 0.0f) * 0.6f) * std::min(m_heat[i] * 1.6f, 1.0f);
            m_moved[i] -= out;
            m_movedHeat[i] -= out * m_heat[i];
            for (int k = 0; k < 8; ++k) {
                m_moved[i + around[k]] += out * parts[k] / sum;
                m_movedHeat[i + around[k]] += out * parts[k] / sum * m_heat[i];
            }
        }
    for (size_t i = 0; i < m_lava.size(); ++i) {
        if (m_lava[i] <= 0 && m_moved[i] <= 0) continue;
        const float before = m_lava[i], heat = before * m_heat[i] + m_movedHeat[i];
        m_lava[i] = std::max(before + m_moved[i], 0.0f);
        // Thin lava cools faster.
        m_heat[i] = m_lava[i] > 1e-5f ? std::clamp(heat / m_lava[i] - kCools * std::min(0.03f / m_lava[i], 4.0f), 0.0f, 1.0f) : 0.0f;
    }
}

void Landmarks::beginCrater() {
    std::uniform_real_distribution<float> any(0, 1);
    // Small ones are more common. The first is large.
    const bool first = m_landmark == m_volcanoes;
    const float t = first ? 0.85f : std::pow(any(m_random), 2.2f);
    m_place = choosePlace(m_settings.craterSize * kSmallCrater * std::pow(kLargeCrater / kSmallCrater, t), 0.18f);
    float sum = 0;
    int count = 0;
    for (int y = 0; y < m_rows; ++y)
        for (int x = 0; x < m_columns; ++x)
            if (std::hypot(x * m_cellX - m_place.x, y * m_cellY - m_place.y) < m_place.radius) { sum += m_before[size_t(y) * m_columns + x] + m_lavaBefore[size_t(y) * m_columns + x]; ++count; }
    m_base = sum / float(std::max(count, 1));
    m_mouth = any(m_random) * 2 * kPi;  // turns the pattern of what it throws out
}

void Landmarks::dig(float part) {
    const float radius = m_place.radius * std::sqrt(part), scale = radius / m_unit;
    const bool peak = m_place.radius > 0.075f;  // the ground springs back in the middle of large ones
    for (int y = 0; y < m_rows; ++y)
        for (int x = 0; x < m_columns; ++x) {
            const float dx = x * m_cellX - m_place.x, dy = y * m_cellY - m_place.y, away = std::hypot(dx, dy);
            if (away > m_place.radius * 3.5f) continue;
            const size_t i = size_t(y) * m_columns + x;
            const float r = away / radius * (1 + 0.16f * m_bumps[i]);
            const float before = m_before[i] + m_lavaBefore[i];
            const float inside = 1 - smooth((r - 0.75f) / 0.5f);
            float shape = r < 1 ? kRim - kCraterDepth * (1 - smooth((r - 0.25f) / 0.75f)) : kRim * std::pow(r, -3.5f) * smooth((3.3f - r) / 1.5f);
            if (peak) shape += 0.17f * std::exp(-r * r * 45);
            // The rim follows the ground around it, and the floor is level.
            const float height = before + (m_base - before) * inside * 0.75f + scale * shape;
            const float thrown = std::pow(std::max(1 - (r - 1) / 2.2f, 0.0f), 1.5f), angle = std::atan2(dy, dx) + m_mouth;
            const float rays = 0.55f + 0.45f * std::sin(angle * 7 + 3 * std::sin(angle * 3) + m_bumps[i] * 2);
            const float gone = 1 - smooth((r - 0.9f) / 0.3f);
            m_lava[i] = 0;
            m_ground[i] = std::max(height, 0.0f);
            if (r > 1.05f) {  // keeps the lava apart from the ground out here
                m_lava[i] = std::min(m_lavaBefore[i], m_ground[i]);
                m_ground[i] -= m_lava[i];
            }
            m_stones[i] = std::max(m_stonesBefore[i], part * (r < 1 ? 0.75f + 0.25f * r : thrown * (r < 1.3f ? 1 : rays)));
            m_ash[i] = m_ashBefore[i] * (1 - gone);
        }
}

void Landmarks::result(std::vector<float>& heights, float scale) const {
    for (size_t i = 0; i < heights.size(); ++i) heights[i] = (m_ground[i] + m_lava[i]) * scale;
}

void Landmarks::describe(float glow, std::vector<uint32_t>& texels) const {
    texels.resize(m_lava.size());
    for (size_t i = 0; i < m_lava.size(); ++i) {
        const float lava = m_lava[i] / 0.012f;
        texels[i] = toByte(lava) | toByte(m_heat[i] * glow * std::min(lava, 1.0f)) << 8 | toByte(m_ash[i]) << 16 | toByte(m_stones[i]) << 24;
    }
}
