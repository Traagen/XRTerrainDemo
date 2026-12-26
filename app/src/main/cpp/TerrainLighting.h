#pragma once
#include "Terrain.h"
#include <cstdint>
#include <vector>

// Works out the light that reaches every sample of a terrain, so that the shader only has to look it up.
class TerrainLighting {
public:
    // Direction to the sun in terrain space: x across, y away from the viewer, z up.
    static constexpr float kToSun[3] = {-0.79f, 0.38f, 0.48f};

    // Fills one RGBA8 texel for each height: the normal's x and y, how much of the sun is visible, and
    // how much of the sky.
    void bake(const Terrain& terrain, std::vector<uint32_t>& texels);

private:
    struct Grid {
        unsigned columns, rows;
        float spacingX, spacingY;
        std::vector<float> heights;  // with an empty column at either end of each row
        std::vector<float> light;
    };
    void addLight(Grid& grid, float x, float y, float rise, float weight);
    static void follow(const float* before, const float* shadowBefore, const float* height, float* shadow, float* light,
                       int columns, float part, float drop, float softness, float weight);
    void addLightFrom(float x, float y, float rise, float weight);
    static void copyTurned(const std::vector<float>& from, unsigned columns, unsigned rows, std::vector<float>& to);

    // Light is followed from row to row, so light that comes along the rows uses a copy with x and y swapped.
    Grid m_grid, m_turned;
    std::vector<float> m_shadow, m_nextShadow, m_sun, m_turnedBack;
};
