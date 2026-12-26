#include "Erosion.h"
#include <algorithm>
#include <cmath>
#include <random>

namespace {
constexpr float kInertia = 0.05f;       // how much a drop keeps its direction instead of turning downhill
constexpr float kCapacity = 3;          // how much ground a drop carries, for its slope, speed and size
constexpr float kLeastSlope = 0.01f;    // so that drops still carry something on level ground
constexpr float kPickUp = 0.25f, kLetGo = 0.35f;  // parts of the difference from its capacity, every step
constexpr float kEvaporation = 0.03f, kGravity = 4;
constexpr int kLifetime = 48;           // steps, each one cell long
constexpr int kRadius = 2;              // cells
constexpr float kDry = 0.01f;           // rain below this height would do nothing
constexpr float kCliff = 0.75f;         // height for each metre along, where stones break loose
constexpr float kStonesLeft = 0.9f;     // part that a drop still has after every step away from a cliff

uint32_t toByte(float v) { return uint32_t(std::clamp(v, 0.0f, 1.0f) * 255 + 0.5f); }
}

Erosion::Erosion(unsigned columns, unsigned rows, float spacing, float unit, unsigned seed)
    : m_columns(columns), m_rows(rows), m_seed(seed), m_unit(unit), m_spacing(spacing), m_marks(size_t(columns) * rows), m_protected(m_marks.size(), 0) {
    float sum = 0;
    for (int y = -kRadius; y <= kRadius; ++y)
        for (int x = -kRadius; x <= kRadius; ++x) {
            const float weight = kRadius + 0.5f - std::hypot(float(x), float(y));
            if (weight <= 0) continue;
            m_brush.push_back({x, y, weight});
            sum += weight;
        }
    for (Offset& o : m_brush) o.weight /= sum;
}

void Erosion::run(std::vector<float>& heights, unsigned batch) {
    ++m_batches;
    std::seed_seq seed{m_seed, batch, 0x7a14u};
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> x(1, float(m_columns - 2)), y(1, float(m_rows - 2));
    for (unsigned i = 0; i < kBatch; ++i) {
        const float startX = x(random), startY = y(random);
        rain(heights, startX, startY);
    }
}

void Erosion::rain(std::vector<float>& heights, float x, float y) {
    float dirX = 0, dirY = 0, speed = 1, water = 1, carried = 0, stones = 0;
    const int w = int(m_columns), h = int(m_rows);
    for (int step = 0; step < kLifetime; ++step) {
        const int cellX = int(x), cellY = int(y);
        const float fx = x - cellX, fy = y - cellY;
        float* cell = &heights[size_t(cellY) * w + cellX];
        const float a = cell[0], b = cell[1], c = cell[w], d = cell[w + 1];
        const float height = (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
        if (step == 0 && height < kDry * m_unit) return;
        const float slopeX = ((b - a) * (1 - fy) + (d - c) * fy) / m_unit, slopeY = ((c - a) * (1 - fx) + (d - b) * fx) / m_unit;
        // The slopes are for each cell, which is short compared with the unit, so inertia needs the direction only.
        const float steepness = std::hypot(slopeX, slopeY);
        if (steepness > 0) {
            dirX = dirX * kInertia - slopeX / steepness * (1 - kInertia);
            dirY = dirY * kInertia - slopeY / steepness * (1 - kInertia);
        }
        stones = steepness * m_unit > kCliff * m_spacing ? 1 : stones * kStonesLeft;
        Marks* marks = &m_marks[size_t(cellY) * w + cellX];
        auto mark = [&](Marks& m, float part) {
            m.water += part;
            m.stones += part * stones;
        };
        mark(marks[0], (1 - fx) * (1 - fy));
        mark(marks[1], fx * (1 - fy));
        mark(marks[w], (1 - fx) * fy);
        mark(marks[w + 1], fx * fy);
        const float length = std::hypot(dirX, dirY);
        if (length < 1e-6f) return;
        dirX /= length;
        dirY /= length;
        x += dirX;
        y += dirY;
        const bool gone = x < 1 || y < 1 || x >= w - 2 || y >= h - 2;
        float drop = 0;
        if (!gone) {
            const int nextX = int(x), nextY = int(y);
            const float gx = x - nextX, gy = y - nextY;
            const float* n = &heights[size_t(nextY) * w + nextX];
            drop = (height - (n[0] * (1 - gx) + n[1] * gx) * (1 - gy) - (n[w] * (1 - gx) + n[w + 1] * gx) * gy) / m_unit;
        }
        if (gone) return;  // takes along what it carries

        const float capacity = std::max(drop, kLeastSlope) * speed * water * kCapacity;
        if (drop < 0 || carried > capacity) {
            // Fills the hollow that it ran into, or drops what it can't carry any more.
            const float amount = drop < 0 ? std::min(-drop, carried) : (carried - capacity) * kLetGo;
            carried -= amount;
            auto add = [&](int cx, int cy, float part) {
                if (cx <= 0 || cy <= 0 || cx >= w - 1 || cy >= h - 1 || m_protected[size_t(cy) * w + cx]) return;
                heights[size_t(cy) * w + cx] += amount * part * m_unit;
                m_marks[size_t(cy) * w + cx].settled += amount * part;
            };
            add(cellX, cellY, (1 - fx) * (1 - fy));
            add(cellX + 1, cellY, fx * (1 - fy));
            add(cellX, cellY + 1, (1 - fx) * fy);
            add(cellX + 1, cellY + 1, fx * fy);
        } else {
            // Never digs deeper than the drop, which would leave a hole behind it.
            const float amount = std::min((capacity - carried) * kPickUp, drop);
            for (const Offset& o : m_brush) {
                const int cx = cellX + o.x, cy = cellY + o.y;
                if (cx <= 0 || cy <= 0 || cx >= w - 1 || cy >= h - 1 || m_protected[size_t(cy) * w + cx]) continue;
                float& target = heights[size_t(cy) * w + cx];
                const float taken = std::min(amount * o.weight, target / m_unit);
                target -= taken * m_unit;
                carried += taken;
                m_marks[size_t(cy) * w + cx].worn += taken;
            }
        }
        speed = std::sqrt(std::max(speed * speed + drop * kGravity, 0.0f));
        water *= 1 - kEvaporation;
    }
}

void Erosion::describe(std::vector<uint32_t>& texels) const {
    // Compared with what every sample would get if all drops ran equally far, so that it doesn't grow with the rain.
    const float usualWater = std::max(float(m_batches) * kBatch * kLifetime / 2 / m_marks.size(), 1e-3f);
    texels.resize(m_marks.size());
    for (size_t i = 0; i < m_marks.size(); ++i) {
        const Marks& m = m_marks[i];
        const float change = m.settled - m.worn;  // the same ground often moves several times
        texels[i] = toByte(-change * 5) | toByte(change * 10) << 8 | toByte(m.water / (m.water + 2 * usualWater)) << 16 |
                    toByte(m.stones / (m.water + 0.2f * usualWater)) << 24;
    }
}
