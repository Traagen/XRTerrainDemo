#include "TerrainLighting.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr float kPi = 3.14159265f;
constexpr size_t kPad = 1;
constexpr int kSkyDirections = 8;
// Rings of sky at these angles above the horizon, and how much each adds to the light on level ground.
constexpr struct { float angle, weight; } kSky[] = {{0.17f, 0.12f}, {0.52f, 0.30f}, {0.98f, 0.58f}};
// Several suns close together make the edges of shadows softer further from what casts them.
constexpr float kSunSpread = 0.035f;  // radians

uint32_t toByte(float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); }
}

void TerrainLighting::copyTurned(const std::vector<float>& from, unsigned columns, unsigned rows, std::vector<float>& to) {
    to.resize(from.size());
    constexpr unsigned kBlock = 32;  // keeps both sides in the cache
    for (unsigned top = 0; top < rows; top += kBlock)
        for (unsigned left = 0; left < columns; left += kBlock)
            for (unsigned y = top; y < std::min(top + kBlock, rows); ++y)
                for (unsigned x = left; x < std::min(left + kBlock, columns); ++x) to[size_t(x) * rows + y] = from[size_t(y) * columns + x];
}

// One row of addLight. The arrays never overlap, and saying so lets the compiler handle many columns at once.
void TerrainLighting::follow(const float* __restrict before, const float* __restrict shadowBefore, const float* __restrict height,
                             float* __restrict shadow, float* __restrict light, int columns, float part, float drop, float softness, float weight) {
    for (int c = 0; c < columns; ++c) {
        const float a = before[c] > shadowBefore[c] ? before[c] : shadowBefore[c];
        const float b = before[c + 1] > shadowBefore[c + 1] ? before[c + 1] : shadowBefore[c + 1];
        const float edge = a + (b - a) * part - drop;
        shadow[c] = edge;
        float hidden = (edge - height[c]) * softness;
        hidden = hidden > 0 ? hidden : 0;
        hidden = hidden < 1 ? hidden : 1;
        light[c] += weight * (1 - hidden);
    }
}

// Adds light that comes from (x, y), rising by this much for each metre, wherever nothing is in its way.
// Carries the height of the shadow along from row to row, which reaches any distance in a single pass.
void TerrainLighting::addLight(Grid& g, float x, float y, float rise, float weight) {
    const ptrdiff_t stride = ptrdiff_t(g.columns + 2 * kPad);
    const float shift = x / std::abs(y) * g.spacingY / g.spacingX;  // columns towards the light for each row
    const float drop = rise * std::hypot(x, y) / std::abs(y) * g.spacingY;
    const int whole = shift < 0 ? -1 : 0;
    const float part = shift - whole;
    const float softness = 1 / (0.7f * std::max(g.spacingX, g.spacingY) * std::max(rise, 0.3f));
    m_shadow.assign(size_t(stride) + 2, 0.0f);
    m_nextShadow.assign(size_t(stride) + 2, 0.0f);
    for (unsigned i = 0; i < g.rows; ++i) {
        const unsigned row = y < 0 ? i : g.rows - 1 - i;  // starts at the side that the light comes from
        const float* height = &g.heights[size_t(row) * stride + kPad];
        float* light = &g.light[size_t(row) * g.columns];
        if (i == 0) {
            for (unsigned c = 0; c < g.columns; ++c) light[c] += weight;
        } else {
            const float* before = (y < 0 ? height - stride : height + stride) + whole;
            follow(before, m_shadow.data() + kPad + whole, height, m_nextShadow.data() + kPad, light, g.columns, part, drop, softness, weight);
            std::swap(m_shadow, m_nextShadow);
        }
    }
}

void TerrainLighting::addLightFrom(float x, float y, float rise, float weight) {
    if (std::abs(x) / m_grid.spacingX <= std::abs(y) / m_grid.spacingY) addLight(m_grid, x, y, rise, weight);
    else addLight(m_turned, y, x, rise, weight);
}

void TerrainLighting::bake(const Terrain& terrain, std::vector<uint32_t>& texels) {
    const unsigned columns = terrain.columns(), rows = terrain.rows();
    const std::vector<float>& heights = terrain.heights();
    const float spacingX = terrain.width() / (columns - 1), spacingY = terrain.depth() / (rows - 1);
    auto prepare = [](Grid& g, unsigned c, unsigned r, float sx, float sy) {
        g.columns = c; g.rows = r; g.spacingX = sx; g.spacingY = sy;
        g.heights.assign(size_t(c + 2 * kPad) * r, 0.0f);
        g.light.assign(size_t(c) * r, 0.0f);
    };
    prepare(m_grid, columns, rows, spacingX, spacingY);
    prepare(m_turned, rows, columns, spacingY, spacingX);
    copyTurned(heights, columns, rows, m_turnedBack);
    for (unsigned y = 0; y < rows; ++y) std::copy_n(&heights[size_t(y) * columns], columns, &m_grid.heights[size_t(y) * (columns + 2 * kPad) + kPad]);
    for (unsigned x = 0; x < columns; ++x) std::copy_n(&m_turnedBack[size_t(x) * rows], rows, &m_turned.heights[size_t(x) * (rows + 2 * kPad) + kPad]);

    // Adds up both grids, and clears them for the next light.
    auto collect = [&](std::vector<float>& total) {
        copyTurned(m_turned.light, rows, columns, m_turnedBack);
        total.resize(heights.size());
        for (size_t i = 0; i < total.size(); ++i) total[i] = m_grid.light[i] + m_turnedBack[i];
        std::fill(m_grid.light.begin(), m_grid.light.end(), 0.0f);
        std::fill(m_turned.light.begin(), m_turned.light.end(), 0.0f);
    };
    const float azimuth = std::atan2(kToSun[1], kToSun[0]), elevation = std::atan2(kToSun[2], std::hypot(kToSun[0], kToSun[1]));
    constexpr int kAcross[] = {1, -2, 0, 2, -1};
    for (int i = -2; i <= 2; ++i) {
        const float a = azimuth + kSunSpread * float(kAcross[i + 2]) / 2, e = elevation + kSunSpread * i / 2;
        addLightFrom(std::cos(a), std::sin(a), std::tan(e), 0.2f);
    }
    collect(m_sun);
    for (const auto& ring : kSky)
        for (int i = 0; i < kSkyDirections; ++i) {
            const float a = (i + 0.5f) * 2 * kPi / kSkyDirections;
            addLightFrom(std::cos(a), std::sin(a), std::tan(ring.angle), ring.weight / kSkyDirections);
        }
    std::vector<float>& sky = m_shadow;
    collect(sky);

    texels.resize(heights.size());
    for (unsigned y = 0; y < rows; ++y) {
        const unsigned down = y > 0 ? y - 1 : y, up = y + 1 < rows ? y + 1 : y;
        for (unsigned x = 0; x < columns; ++x) {
            const unsigned left = x > 0 ? x - 1 : x, right = x + 1 < columns ? x + 1 : x;
            const size_t row = size_t(y) * columns;
            const float dx = (heights[row + left] - heights[row + right]) / ((right - left) * spacingX);
            const float dy = (heights[size_t(down) * columns + x] - heights[size_t(up) * columns + x]) / ((up - down) * spacingY);
            const float scale = 0.5f / std::sqrt(dx * dx + dy * dy + 1);
            texels[row + x] = toByte(dx * scale + 0.5f) | toByte(dy * scale + 0.5f) << 8 | toByte(m_sun[row + x]) << 16 | toByte(sky[row + x]) << 24;
        }
    }
}
