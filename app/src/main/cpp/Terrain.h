#pragma once
#include <random>
#include <vector>

// What shapes a terrain. The defaults are the original demo's values. Height and spacing also
// depend on the size of the terrain; see Terrain.
struct GeneratorSettings {
    float height = 1;        // times the usual height for the size
    float steps = 500;       // how many rounds of faults to add up
    float levels = 5;        // each fault splits its area in two, this many times over
    float detail = 0.5f;     // height of each level compared to the one before
    float spread = 45;       // degrees that a fault can stray from square to its parent
    float smoothing = 0.1f;  // how much each point follows its neighbour, every step
    float edge = 4;          // how steeply the terrain rises from its border
    float speed = 1;         // steps for each frame, if there is time

    bool operator==(const GeneratorSettings&) const = default;
};

// Heightmap grown over many frames by fault formation. Heights and extents are in metres.
// Ported from Terrain.cpp in HoloLensTerrainGenDemo.
class Terrain {
public:
    static constexpr float kMinSide = 0.15f, kMaxArea = 8.0f;  // metres and square metres

    Terrain(float widthMetres, float depthMetres, const GeneratorSettings& settings, unsigned seed = std::random_device{}());

    // Runs the next steps. Returns false once the terrain is finished.
    bool update();
    // Flattens the terrain so that it grows again, with a different shape.
    void reset();
    // Rescales the terrain if only its height changed. Otherwise it grows again with the same
    // faults, so that the effect of a setting can be compared. Returns whether it is growing.
    bool apply(const GeneratorSettings& settings);

    float width() const { return m_width; }
    float depth() const { return m_depth; }
    unsigned columns() const { return m_columns; }
    unsigned rows() const { return m_rows; }
    unsigned seed() const { return m_seed; }
    const std::vector<float>& heights() const { return m_heights; }
    float maxHeight() const;
    // Height at a position in metres from the corner, or 0 outside the terrain.
    float heightAt(float x, float y) const;
    // How tall terrains of this size usually are, compared to the original demo's on a table.
    // Colours follow this too, so that small terrains also have peaks.
    float sizeScale() const { return m_sizeScale; }

private:
    struct Vec2 { float x = 0, y = 0; };
    struct Fault { Vec2 start, end; };

    void step();
    void buildFaultTree();
    void iterateFaultFormation(float amplitude);
    void smooth(float filter);

    float m_width, m_depth, m_sizeScale;
    unsigned m_columns, m_rows;
    GeneratorSettings m_settings;
    std::vector<float> m_heights;
    std::vector<Fault> m_faults;  // complete binary tree: the children of i are 2i+1 (left) and 2i+2 (right)
    unsigned m_seed;
    std::mt19937 m_random;
    unsigned m_iteration = 0;
};
