#pragma once
#include "Erosion.h"
#include "GlacialErosion.h"
#include "Landmarks.h"
#include "RidgeGrowth.h"
#include "RidgedNoise.h"
#include "RiverErosion.h"
#include "SandDunes.h"
#include "SpectralNoise.h"
#include <functional>
#include <memory>
#include <optional>
#include <random>
#include <vector>

// What shapes a terrain. Each step has its own settings, and the usual values are the defaults. Those of faults are the
// original demo's. Height and spacing also depend on the size of the terrain; see Terrain. Whatever a slider can
// change is a float, even if it only takes whole numbers. Each group needs its own operator==, or the one of its base
// would leave out what it adds.
struct GeneratorSettings {
    enum class Method { Faults, Noise, Ridges, Rivers, Colonization, Dunes };
    Method method = Method::Faults;
    float height = 1;        // times the usual height for the size
    float border = 0.24f;    // width of the strip where the terrain comes down to its border, as a part of the shorter side
    float speed = 1;         // steps for each frame, if there is time
    float erosion = 1;       // how much rain falls once the terrain has its shape

    struct Faults {
        float steps = 500;       // how many rounds of faults to add up
        float levels = 5;        // each fault splits its area in two, this many times over
        float detail = 0.5f;     // height of each level compared to the one before
        float spread = 45;       // degrees that a fault can stray from square to its parent
        float smoothing = 0.1f;  // how much each point follows its neighbour, every step
        bool operator==(const Faults&) const = default;
    } faults;
    struct Noise : SpectralNoise::Settings {
        float valleys = 1.6f;    // above 1 widens the valleys and sharpens the peaks
        bool operator==(const Noise&) const = default;
    } noise;
    struct Ridges : RidgedNoise::Settings {
        float valleys = 1.4f;    // as above
        bool operator==(const Ridges&) const = default;
    } ridges;
    struct Rivers : RiverErosion::Settings {
        float age = 1;           // times the usual
        bool operator==(const Rivers&) const = default;
    } rivers;
    RidgeGrowth::Settings colonization;
    struct Dunes : SandDunes::Settings {
        float age = 1;           // times the usual
        bool keepBlowing = true; // the dunes move on when they are done
        bool operator==(const Dunes&) const = default;
    } dunes;                     // these get no landmarks, glaciers or rain

    struct Marks : Landmarks::Settings {
        float glow = 0.6f;       // of the lava
        bool operator==(const Marks&) const = default;
    } landmarks;
    struct Ice : GlacialErosion::Settings {
        bool on = false;
        bool operator==(const Ice&) const = default;
    } glaciers;

    bool operator==(const GeneratorSettings&) const = default;
};

// Heightmap grown over many frames, by one of several generators, given volcanoes and craters, if wanted, and then eroded
// by glaciers, if wanted, and by rain. Heights and extents
// are in metres. The faults are ported from Terrain.cpp in HoloLensTerrainGenDemo.
class Terrain {
public:
    static constexpr float kMinSide = 0.15f, kMaxArea = 8.5f;  // metres and square metres

    Terrain(float widthMetres, float depthMetres, const GeneratorSettings& settings, unsigned seed);

    // Runs the next steps. Returns false once the terrain is finished, which dunes may never be.
    bool update();
    // What it is busy with, and how much of that is done, from 0 to 1, if that is known. Nothing once it is finished.
    struct Stage { const char* name; std::optional<float> done; };
    std::optional<Stage> stage() const;
    // Whether it is made of sand, and where the wind blows to.
    bool sandy() const { return m_settings.method == GeneratorSettings::Method::Dunes; }
    float windDirection() const { return m_settings.dunes.direction; }
    // Whether the last update changed the heights. It may have to wait for work in the background.
    bool changed() const { return m_changed; }
    // Flattens the terrain so that it grows again, with a different shape.
    void reset(unsigned seed);
    // Rescales the terrain if only its height changed, and reshapes noise at once. Otherwise it
    // grows again, though other glaciers only need to start over from the shape. The random numbers stay the same, so that the effect of a setting can be
    // compared.
    void apply(const GeneratorSettings& settings);
    // Brings back a terrain that had this seed.
    void restore(const GeneratorSettings& settings, unsigned seed);
    // Whether applying these keeps the terrain visible, so that it can follow a slider.
    bool appliesAtOnce(const GeneratorSettings& settings) const;
    // Completes noise without growing it, except for the glaciers and the rain. The other generators take too long for that.
    void finishNoise();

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
    // How tall terrains of this size usually are, compared to the original demo's on a table.
    // Colours follow this too, so that small terrains also have peaks.
    float sizeScale() const { return m_sizeScale; }

private:
    struct Vec2 { float x = 0, y = 0; };
    struct Fault { Vec2 start, end; };

    static bool isNoise(const GeneratorSettings& settings) {
        return settings.method == GeneratorSettings::Method::Noise || settings.method == GeneratorSettings::Method::Ridges;
    }
    unsigned stepCount(const GeneratorSettings& settings) const;
    unsigned stepCount() const { return stepCount(m_settings); }
    unsigned rainCount() const;
    static Landmarks::Settings landmarks(const GeneratorSettings& settings);
    bool building() const { return landmarks(m_settings) != Landmarks::Settings{} && !(m_landmarks && m_landmarks->finished()); }
    bool freezing() const { return m_settings.glaciers.on && !sandy() && !(m_glaciers && m_glaciers->finished()); }
    bool growing() const { return m_iteration < stepCount() || building() || freezing() || m_rain < rainCount() || (sandy() && m_settings.dunes.keepBlowing); }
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
