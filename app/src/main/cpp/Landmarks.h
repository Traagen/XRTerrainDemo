#pragma once
#include <cstdint>
#include <random>
#include <vector>

// Adds volcanoes with lava flows to a finished heightmap, and then craters from impacts, one after another.
class Landmarks {
public:
    struct Settings {
        float volcanoes = 0;              // how many
        float volcanoSize = 1, lava = 1;  // times the usual
        float craters = 0;                // how many
        float craterSize = 1;             // times the usual
        bool operator==(const Settings&) const = default;
    };

    // Heights are in parts of the unit, which is in the same measure as the size.
    Landmarks(std::vector<float> heights, unsigned columns, unsigned rows, float width, float depth, float unit, const Settings& settings, unsigned seed);

    // Runs the next step. Returns false once everything is there.
    bool step();
    bool finished() const { return m_landmark >= m_volcanoes + m_craters; }
    float progress() const;  // from 0 to 1
    // The heights with everything so far.
    void result(std::vector<float>& heights, float scale) const;
    // What covers every sample, as RGBA8: lava, its heat times the glow, ash, and stones that an impact threw out.
    void describe(float glow, std::vector<uint32_t>& texels) const;
    const std::vector<float>& lava() const { return m_lava; }

private:
    struct Place { float x, y, radius; };  // in shorter sides
    Place choosePlace(float radius, float margin);
    void beginVolcano();
    void raise(float part);
    void erupt();
    void beginCrater();
    void dig(float part);

    int m_columns, m_rows;
    float m_cellX, m_cellY, m_width, m_depth, m_unit;  // in shorter sides
    Settings m_settings;
    unsigned m_volcanoes, m_craters;
    std::mt19937 m_random;
    unsigned m_landmark = 0, m_step = 0;  // which one is being made, and for how long

    std::vector<Place> m_places;
    Place m_place{};
    float m_height = 0, m_base = 0, m_mouth = 0;  // of the volcano, the ground below it, and the radius of its crater
    std::vector<float> m_bumps;     // to make circles uneven
    std::vector<int> m_vents;
    int m_lake = 0;                 // the middle of the crater
    std::vector<float> m_before, m_ground, m_lava, m_heat, m_ash, m_stones;
    std::vector<float> m_ashBefore, m_stonesBefore, m_lavaBefore, m_moved, m_movedHeat;
};
