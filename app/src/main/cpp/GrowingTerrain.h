#pragma once
#include "Terrain.h"
#include "TerrainLighting.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <optional>
#include <random>
#include <thread>
#include <vector>

// Grows and lights a terrain in the background, a step for each frame, so that drawing never waits for it. If a step
// takes longer than a frame, the terrain grows more slowly instead.
class GrowingTerrain {
public:
    // One value for each sample.
    struct Maps {
        std::vector<float> heights;
        std::vector<uint32_t> light, ground, ice, landmarks;  // see TerrainLighting::bake, and Terrain for the others
        float highest = 0, windDirection = 0;
        bool sandy = false;
    };

    // Noise can be there from the start, instead of growing. That takes longer.
    GrowingTerrain(float widthMetres, float depthMetres, const GeneratorSettings& settings, unsigned seed = std::random_device{}(), bool finishNoise = false);
    ~GrowingTerrain();
    GrowingTerrain(const GrowingTerrain&) = delete;
    GrowingTerrain& operator=(const GrowingTerrain&) = delete;

    // Shows what the background has finished, and lets it go on. Call this once for each frame. Returns whether the
    // maps changed.
    bool update();

    // These take effect after the step that is running; see Terrain.
    void apply(const GeneratorSettings& settings);
    // While a slider moves: does nothing if the terrain would have to grow again.
    void follow(const GeneratorSettings& settings) { m_followed = settings; }
    void restore(const GeneratorSettings& settings, unsigned seed);
    void reset();

    // What is shown now.
    const Maps& maps() const { return m_shown; }
    std::optional<Terrain::Stage> stage() const { return m_shownStage; }
    float heightAt(float x, float y) const;  // metres from the corner; 0 outside the terrain

    unsigned seed() const { return m_seed; }
    float width() const { return m_terrain.width(); }
    float depth() const { return m_terrain.depth(); }
    unsigned columns() const { return m_terrain.columns(); }
    unsigned rows() const { return m_terrain.rows(); }
    float sizeScale() const { return m_terrain.sizeScale(); }

private:
    void work();
    void step();
    void fillMaps();

    unsigned m_seed;
    std::vector<std::function<void(Terrain&)>> m_changes;  // for the next step
    std::optional<GeneratorSettings> m_followed;           // after those
    Maps m_shown;
    std::optional<Terrain::Stage> m_shownStage;

    // The background uses these while it is busy, and the rest of the program while it isn't. Only the size of the
    // terrain, which never changes, can be read at any time.
    Terrain m_terrain;
    TerrainLighting m_lighting;
    std::vector<std::function<void(Terrain&)>> m_nextChanges;
    std::optional<GeneratorSettings> m_nextFollowed;
    Maps m_next;
    bool m_growing = true, m_changed = false;

    std::atomic<bool> m_busy = false, m_stop = false;
    std::thread m_thread;
};
