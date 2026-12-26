#pragma once
#include <vector>

// Wears down a heightmap with raindrops, one after another. Each runs downhill, picks up ground where it
// speeds up and drops it where it slows down, which carves gullies and fills valleys.
class Erosion {
public:
    // Drops come in batches, and each batch has its own random numbers.
    static constexpr unsigned kBatch = 256;

    // The unit is the usual height of the highest peak, in the same measure as the heights.
    Erosion(unsigned columns, unsigned rows, float unit, unsigned seed);
    // The border always stays as it is.
    void run(std::vector<float>& heights, unsigned batch);

private:
    void rain(std::vector<float>& heights, float x, float y);

    struct Offset { int x, y; float weight; };
    unsigned m_columns, m_rows, m_seed;
    float m_unit;
    std::vector<Offset> m_brush;  // the cells that a drop takes ground from
};
