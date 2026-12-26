#pragma once
#include "Erosion.h"
#include "SpectralNoise.h"
#include <memory>
#include <random>
#include <vector>

// What shapes a terrain. The defaults are the original demo's values. Height and spacing also
// depend on the size of the terrain; see Terrain.
struct GeneratorSettings {
    enum class Method { Faults, Noise };
    Method method = Method::Faults;
    float height = 1;        // times the usual height for the size
    float edge = 4;          // how steeply the terrain rises from its border
    float speed = 1;         // steps for each frame, if there is time
    float erosion = 1;       // how much rain falls once the terrain has its shape

    // For faults
    float steps = 500;       // how many rounds of faults to add up
    float levels = 5;        // each fault splits its area in two, this many times over
    float detail = 0.5f;     // height of each level compared to the one before
    float spread = 45;       // degrees that a fault can stray from square to its parent
    float smoothing = 0.1f;  // how much each point follows its neighbour, every step

    // For noise
    float slope = 2;         // how much weaker short waves are; see SpectralNoise
    float features = 1;      // size of the largest hills, compared to the shorter side
    float valleys = 1.6f;    // above 1 widens the valleys and sharpens the peaks

    bool operator==(const GeneratorSettings&) const = default;
};

// Heightmap grown over many frames, by fault formation or from filtered noise, and then eroded. Heights and extents
// are in metres. The faults are ported from Terrain.cpp in HoloLensTerrainGenDemo.
class Terrain {
public:
    static constexpr float kMinSide = 0.15f, kMaxArea = 8.0f;  // metres and square metres

    Terrain(float widthMetres, float depthMetres, const GeneratorSettings& settings, unsigned seed = std::random_device{}());

    // Runs the next steps. Returns false once the terrain is finished.
    bool update();
    // Flattens the terrain so that it grows again, with a different shape.
    void reset();
    // Rescales the terrain if only its height changed, and reshapes noise at once. Otherwise it
    // grows again. The random numbers stay the same, so that the effect of a setting can be
    // compared. Returns whether it is growing.
    bool apply(const GeneratorSettings& settings);
    // Whether applying these keeps the terrain visible, so that it can follow a slider.
    bool appliesAtOnce(const GeneratorSettings& settings) const;
    // Completes noise without growing it, except for the erosion. Faults take too long for that. Returns whether it is still growing.
    bool finishNoise();

    float width() const { return m_width; }
    float depth() const { return m_depth; }
    unsigned columns() const { return m_columns; }
    unsigned rows() const { return m_rows; }
    unsigned seed() const { return m_seed; }
    const std::vector<float>& heights() const { return m_heights; }
    // The marks that the erosion left on every sample; see Erosion::describe. All 0 before it.
    void describeGround(std::vector<uint32_t>& texels) const;
    float maxHeight() const;
    // Height at a position in metres from the corner, or 0 outside the terrain.
    float heightAt(float x, float y) const;
    // How tall terrains of this size usually are, compared to the original demo's on a table.
    // Colours follow this too, so that small terrains also have peaks.
    float sizeScale() const { return m_sizeScale; }

private:
    struct Vec2 { float x = 0, y = 0; };
    struct Fault { Vec2 start, end; };

    unsigned stepCount() const;
    unsigned rainCount() const;
    bool growing() const { return m_iteration < stepCount() || m_rain < rainCount(); }
    void erode();
    void undoErosion();
    void restart();
    bool needsRestart(const GeneratorSettings& settings) const;
    void addFaults();
    void evaluateNoise();
    float edgeFalloff(unsigned x, unsigned y) const;
    void buildFaultTree();
    void iterateFaultFormation(float amplitude);
    void smooth(float filter);

    float m_width, m_depth, m_sizeScale;
    unsigned m_columns, m_rows;
    GeneratorSettings m_settings;
    std::vector<float> m_heights;
    std::vector<Fault> m_faults;  // complete binary tree: the children of i are 2i+1 (left) and 2i+2 (right)
    // Made when first needed. The full noise is between these two values.
    std::unique_ptr<SpectralNoise> m_noise;
    float m_noiseLow = 0, m_noiseHigh = 1;
    // Its result is proportional to the height too. The heights from before it are kept, to start again from.
    std::unique_ptr<Erosion> m_erosion;
    std::vector<float> m_uneroded;
    unsigned m_rain = 0;  // batches of drops so far
    unsigned m_seed;
    std::mt19937 m_random;
    unsigned m_iteration = 0;
};
