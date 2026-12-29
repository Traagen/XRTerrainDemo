#pragma once
#include "Erosion.h"
#include "GlacialErosion.h"
#include "Landmarks.h"
#include "RidgeGrowth.h"
#include "RiverErosion.h"
#include "SandDunes.h"
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <vector>

// What shapes a terrain. The defaults for faults are the original demo's values. Height and spacing also
// depend on the size of the terrain; see Terrain.
struct GeneratorSettings {
    enum class Method { Faults, Noise, Ridges, Rivers, Colonization, Dunes };
    Method method = Method::Faults;
    float height = 1;        // times the usual height for the size
    float border = 0.24f;    // width of the strip where the terrain comes down to its border, as a part of the shorter side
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

    // For ridged noise; see RidgedNoise
    float ranges = 1;        // times the usual size
    float sharpness = 0.8f, roughness = 0.5f;
    float bend = 1;          // times the usual
    float ridgeValleys = 1.4f;  // as above

    // For mountains that rise while rivers cut into them; see RiverErosion
    float uplift = 1, rivers = 1;  // times the usual
    float hardness = 0.5f;
    float riverValleys = 1;  // times the usual
    float steepest = 44;     // degrees
    float riverAge = 1;      // times the usual

    // For ridges that branch out by space colonization; see RidgeGrowth
    float summits = 3;       // how many
    float ridgeSpacing = 1;  // times the usual
    float spurs = 3;         // how many times smaller ones follow
    float cover = 0.85f;     // part of the land with mountains
    float winding = 0.5f;
    float ridgeSlope = 1;    // times the usual

    // For sand dunes, which get neither glaciers nor rain; see SandDunes
    float sand = 1;          // times the usual
    float windDirection = 0, windSwing = 0;  // degrees
    float duneAge = 1;       // times the usual
    bool keepBlowing = true; // the dunes move on when they are done

    // Volcanoes and craters on top of any of these but the dunes; see Landmarks
    float volcanoes = 0, craters = 0;  // how many
    float volcanoSize = 1, lava = 1, craterSize = 1;  // times the usual
    float lavaGlow = 0.6f;

    // For an ice age before the rain; see GlacialErosion
    bool glaciers = false;
    bool keepIce = false;    // stop when the ice is at its largest
    float snowLine = 0.45f;  // as a part of the highest peak
    float iceAge = 1;        // times the usual length
    float quarrying = 1, abrasion = 1, sliding = 1, moraines = 1, outwash = 1;  // times the usual

    bool operator==(const GeneratorSettings&) const = default;
};

// Heightmap grown over many frames, by one of several generators, given volcanoes and craters, if wanted, and then eroded
// by glaciers, if wanted, and by rain. Heights and extents
// are in metres. The faults are ported from Terrain.cpp in HoloLensTerrainGenDemo.
class Terrain {
public:
    static constexpr float kMinSide = 0.15f, kMaxArea = 8.0f;  // metres and square metres

    Terrain(float widthMetres, float depthMetres, const GeneratorSettings& settings, unsigned seed = std::random_device{}());

    // Runs the next steps. Returns false once the terrain is finished, which dunes may never be.
    bool update();
    // What it is busy with, and how much of that is done, from 0 to 1, if that is known. Nothing once it is finished.
    struct Stage { const char* name; std::optional<float> done; };
    std::optional<Stage> stage() const;
    // Whether it is made of sand, and where the wind blows to.
    bool sandy() const { return m_settings.method == GeneratorSettings::Method::Dunes; }
    float windDirection() const { return m_settings.windDirection; }
    // Whether the last update changed the heights. It may have to wait for work in the background.
    bool changed() const { return m_changed; }
    // Flattens the terrain so that it grows again, with a different shape.
    void reset();
    // Rescales the terrain if only its height changed, and reshapes noise at once. Otherwise it
    // grows again, though other glaciers only need to start over from the shape. The random numbers stay the same, so that the effect of a setting can be
    // compared. Returns whether it is growing.
    bool apply(const GeneratorSettings& settings);
    // Brings back a terrain that had this seed. Returns whether it is growing.
    bool restore(const GeneratorSettings& settings, unsigned seed);
    // Whether applying these keeps the terrain visible, so that it can follow a slider.
    bool appliesAtOnce(const GeneratorSettings& settings) const;
    // Completes noise without growing it, except for the glaciers and the rain. The other generators take too long for that. Returns whether it is still growing.
    bool finishNoise();

    float width() const { return m_width; }
    float depth() const { return m_depth; }
    unsigned columns() const { return m_columns; }
    unsigned rows() const { return m_rows; }
    unsigned seed() const { return m_seed; }
    const std::vector<float>& heights() const { return m_shown; }
    // The marks that the erosion left on every sample; see Erosion::describe. All 0 before it.
    void describeGround(std::vector<uint32_t>& texels) const;
    // Lava, ash and what impacts threw out; see Landmarks::describe. All 0 without them.
    void describeLandmarks(std::vector<uint32_t>& texels) const;
    // What the glaciers did; see GlacialErosion::describe. All 0 without them.
    void describeIce(std::vector<uint32_t>& texels) const;
    float maxHeight() const;
    // Height at a position in metres from the corner, or 0 outside the terrain.
    float heightAt(float x, float y) const;
    // How tall terrains of this size usually are, compared to the original demo's on a table.
    // Colours follow this too, so that small terrains also have peaks.
    float sizeScale() const { return m_sizeScale; }

private:
    struct Vec2 { float x = 0, y = 0; };
    struct Fault { Vec2 start, end; };

    static bool isNoise(const GeneratorSettings& settings) {
        return settings.method == GeneratorSettings::Method::Noise || settings.method == GeneratorSettings::Method::Ridges;
    }
    unsigned stepCount() const;
    unsigned rainCount() const;
    Landmarks::Settings landmarks(const GeneratorSettings& settings) const;
    bool building() const { return landmarks(m_settings) != Landmarks::Settings{} && !(m_landmarks && m_landmarks->finished()); }
    bool freezing() const { return m_settings.glaciers && !sandy() && !(m_glaciers && m_glaciers->finished()); }
    bool growing() const { return m_iteration < stepCount() || building() || freezing() || m_rain < rainCount() || (sandy() && m_settings.keepBlowing); }
    void advance();
    void show();
    void build();
    void freeze();
    void erode();
    void undoRain();
    void undoErosion();  // the glaciers too
    void undoLandmarks();  // and the erosion
    void restart();
    bool needsRestart(const GeneratorSettings& settings) const;
    bool changesGlaciers(const GeneratorSettings& settings) const;
    void addFaults();
    void evaluateNoise();
    void shapeBorder();
    void makeUnevenness();
    void buildFaultTree();
    void iterateFaultFormation(float amplitude);
    void smooth(float filter);

    float m_width, m_depth, m_sizeScale;
    unsigned m_columns, m_rows;
    GeneratorSettings m_settings;
    std::vector<float> m_grown;    // as the generators make it, with the landmarks, but without coming down to the border
    std::vector<float> m_heights;  // with everything applied, but still as tall as usual
    std::vector<float> m_shown;    // times the height that the user wants. Nothing else depends on that, so that it can change at any time
    std::vector<float> m_uneven, m_broad, m_line;  // for shapeBorder: a pattern from about -1 to 1, broad heights, and one row or column
    std::vector<Fault> m_faults;  // complete binary tree: the children of i are 2i+1 (left) and 2i+2 (right)
    // Fills a grid with noise for a progress from 0 to 1. Made when first needed. The full noise is between these two values.
    std::function<void(float, std::vector<float>&)> m_noise;
    float m_noiseLow = 0, m_noiseHigh = 1;
    std::unique_ptr<RiverErosion> m_rivers;  // also when first needed
    std::unique_ptr<RidgeGrowth> m_ridges;
    std::unique_ptr<SandDunes> m_dunes;
    std::unique_ptr<Landmarks> m_landmarks;
    std::vector<float> m_plain;  // from before them
    // The heights from before each are kept, to start again from.
    std::unique_ptr<GlacialErosion> m_glaciers;
    std::vector<float> m_unfrozen;
    std::unique_ptr<Erosion> m_erosion;
    std::vector<float> m_uneroded;
    unsigned m_rain = 0;  // batches of drops so far
    unsigned m_seed;
    std::mt19937 m_random;
    unsigned m_iteration = 0;
    bool m_changed = false;
};
