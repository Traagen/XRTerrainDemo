#include "RidgedNoise.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>
#include <random>

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kRanges = 1.7f;       // for each shorter side, about
constexpr float kLacunarity = 2.03f;  // not quite 2, so that the crossings of the copies don't line up
constexpr float kLeastWave = 3;       // samples
constexpr float kFeedback = 1.9f;     // how much more copies show up on high ground
constexpr float kRoundest = 0.22f;    // for a sharpness of 0

// Gradient noise, from about -1 to 1.
class Noise {
public:
    explicit Noise(std::mt19937& random) {
        std::iota(m_order, m_order + 256, uint8_t(0));
        for (int i = 255; i > 0; --i) std::swap(m_order[i], m_order[random() % unsigned(i + 1)]);
        for (auto& g : m_gradients) {
            const float angle = float(random() & 0xffff) / 0x10000 * 2 * kPi;
            g[0] = std::cos(angle) * 1.5f;
            g[1] = std::sin(angle) * 1.5f;
        }
    }
    float at(float x, float y) const {
        const float left = std::floor(x), low = std::floor(y);
        const int cx = int(left), cy = int(low);
        const float fx = x - left, fy = y - low;
        auto corner = [&](int dx, int dy) {
            const float* g = m_gradients[m_order[(m_order[(cx + dx) & 255] + cy + dy) & 255]];
            return g[0] * (fx - dx) + g[1] * (fy - dy);
        };
        auto smooth = [](float t) { return t * t * t * (t * (t * 6 - 15) + 10); };
        const float u = smooth(fx), v = smooth(fy);
        const float a = corner(0, 0), b = corner(1, 0), c = corner(0, 1), d = corner(1, 1);
        return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
    }

private:
    uint8_t m_order[256];
    float m_gradients[256][2];
};
}

RidgedNoise::RidgedNoise(unsigned columns, unsigned rows, float width, float depth, const Settings& settings, unsigned seed) : m_samples(size_t(columns) * rows) {
    std::seed_seq seeds{seed, 0x41d6eu};
    std::mt19937 random(seeds);
    const Noise noise(random), bends(random);
    std::uniform_real_distribution<float> any(0, 256);
    const float middleX = any(random), middleY = any(random);
    const float side = std::min(width, depth), cellX = width / side / (columns - 1), cellY = depth / side / (rows - 1);
    float frequency = kRanges / settings.size, strength = 1;
    const float highest = std::max(1 / (kLeastWave * std::max(cellX, cellY)), frequency);

    // Where every sample takes its noise from, and how strong the next copy is there.
    std::vector<float> places(2 * m_samples), weights(m_samples, 1.0f);
    for (unsigned y = 0; y < rows; ++y)
        for (unsigned x = 0; x < columns; ++x) {
            const float px = (x - (columns - 1) * 0.5f) * cellX * frequency, py = (y - (rows - 1) * 0.5f) * cellY * frequency;
            float* place = &places[2 * (size_t(y) * columns + x)];
            place[0] = px + settings.bend * (0.45f * bends.at(px * 0.8f + 31.7f, py * 0.8f + 90.2f) + 0.16f * bends.at(px * 2.3f + 71.1f, py * 2.3f + 5.6f));
            place[1] = py + settings.bend * (0.45f * bends.at(px * 0.8f + 140.3f, py * 0.8f + 11.9f) + 0.16f * bends.at(px * 2.3f + 23.8f, py * 2.3f + 170.4f));
        }
    const float round = (1 - settings.sharpness) * kRoundest, top = std::sqrt(1 + round * round);
    for (float zoom = 1; frequency * zoom <= highest; zoom *= kLacunarity, strength *= settings.roughness) {
        std::vector<float>& layer = m_layers.emplace_back(m_samples);
        const float shiftX = middleX + 37.3f * m_layers.size(), shiftY = middleY + 17.9f * m_layers.size();
        for (size_t i = 0; i < m_samples; ++i) {
            const float n = noise.at(places[2 * i] * zoom + shiftX, places[2 * i + 1] * zoom + shiftY);
            const float ridge = std::max(top - std::sqrt(n * n + round * round), 0.0f), signal = ridge * ridge * weights[i];
            layer[i] = signal * strength;
            weights[i] = std::min(signal * kFeedback, 1.0f);
        }
    }
}

void RidgedNoise::evaluate(float progress, std::vector<float>& grid) const {
    grid.assign(m_samples, 0.0f);
    for (size_t k = 0; k < m_layers.size(); ++k) {
        const float part = std::clamp(progress * float(m_layers.size()) - float(k), 0.0f, 1.0f);
        if (part <= 0) break;
        for (size_t i = 0; i < m_samples; ++i) grid[i] += m_layers[k][i] * part;
    }
}
