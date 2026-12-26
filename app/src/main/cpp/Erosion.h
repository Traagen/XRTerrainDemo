#pragma once
#include <cstdint>
#include <vector>

// Wears down a heightmap with raindrops, one after another. Each runs downhill, picks up ground where it
// speeds up and drops it where it slows down, which carves gullies and fills valleys.
class Erosion {
public:
    // Drops come in batches, and each batch has its own random numbers.
    static constexpr unsigned kBatch = 256;

    // The unit is the usual height of the highest peak, in the same measure as the heights and the spacing.
    Erosion(unsigned columns, unsigned rows, float spacing, float unit, unsigned seed);
    // Only changes the measure. The ground keeps the marks of the rain so far.
    void rescale(float factor) { m_unit *= factor; m_spacing *= factor; }
    // Keeps the rain from changing these samples, such as those under ice: anything but 0.
    void protect(std::vector<uint8_t> samples) { m_protected = std::move(samples); }
    // The border always stays as it is.
    void run(std::vector<float>& heights, unsigned batch);
    // What the rain did to every sample, as RGBA8: ground worn away, ground that settled, water that
    // passed, and how many of the drops had come down a cliff nearby.
    void describe(std::vector<uint32_t>& texels) const;

private:
    void rain(std::vector<float>& heights, float x, float y);

    struct Offset { int x, y; float weight; };
    unsigned m_columns, m_rows, m_seed;
    float m_unit, m_spacing;
    unsigned m_batches = 0;
    struct Marks { float worn = 0, settled = 0, water = 0, stones = 0; };
    std::vector<Marks> m_marks;
    std::vector<uint8_t> m_protected;
    std::vector<Offset> m_brush;  // the cells that a drop takes ground from
};
