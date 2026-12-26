#pragma once
#include <array>
#include <random>
#include <vector>

// Heightmap grown over many frames by fault formation. Heights and extents are in metres,
// with one sample per centimetre. Ported from Terrain.cpp in HoloLensTerrainGenDemo.
class Terrain {
public:
    Terrain(float widthMetres, float depthMetres);

    // Runs one iteration. Returns false once the terrain is finished.
    bool update();
    // Flattens the terrain so that it grows again, with a different shape.
    void reset();

    float width() const { return m_width; }
    float depth() const { return m_depth; }
    unsigned columns() const { return m_columns; }
    unsigned rows() const { return m_rows; }
    const std::vector<float>& heights() const { return m_heights; }
    float maxHeight() const;
    // Height at a position in metres from the corner, or 0 outside the terrain.
    float heightAt(float x, float y) const;

private:
    struct Vec2 { float x = 0, y = 0; };
    struct Fault { Vec2 start, end; };
    static constexpr unsigned kTreeDepth = 5;
    // Complete binary tree: the children of i are 2i+1 (left) and 2i+2 (right).
    using FaultTree = std::array<Fault, (1u << kTreeDepth) - 1>;

    void buildFaultTree(FaultTree& tree);
    void iterateFaultFormation(float amplitude);
    void smooth(float filter);
    float edgeFalloff(float x, float y) const;

    float m_width, m_depth;
    unsigned m_columns, m_rows;
    std::vector<float> m_heights;
    std::default_random_engine m_random;
    unsigned m_iteration = 0;
};
