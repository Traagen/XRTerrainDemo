#include "SmoothNoise.h"

void addBumps(std::vector<float>& grid, unsigned columns, unsigned rows, float cell, float strength, std::mt19937& random) {
    std::uniform_real_distribution<float> any(-1, 1);
    auto smooth = [](float t) { return t * t * (3 - 2 * t); };
    const unsigned across = unsigned(columns / cell) + 2, along = unsigned(rows / cell) + 2;
    std::vector<float> corners(size_t(across) * along);
    for (float& c : corners) c = any(random) * strength;
    for (unsigned y = 0; y < rows; ++y)
        for (unsigned x = 0; x < columns; ++x) {
            const unsigned cx = unsigned(x / cell), cy = unsigned(y / cell);
            const float fx = smooth(x / cell - cx), fy = smooth(y / cell - cy);
            const float* c = &corners[size_t(cy) * across + cx];
            grid[size_t(y) * columns + x] += (c[0] * (1 - fx) + c[1] * fx) * (1 - fy) + (c[across] * (1 - fx) + c[across + 1] * fx) * fy;
        }
}
