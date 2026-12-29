#include "GrowingTerrain.h"
#include <algorithm>
#include <cmath>
#include <utility>

GrowingTerrain::GrowingTerrain(float widthMetres, float depthMetres, const GeneratorSettings& settings, unsigned seed, bool finishNoise)
    : m_seed(seed), m_terrain(widthMetres, depthMetres, settings, seed) {
    if (finishNoise) m_terrain.finishNoise();
    fillMaps();
    m_shown = m_next;
    m_shownStage = m_terrain.stage();
    m_thread = std::thread([this] { work(); });
}

GrowingTerrain::~GrowingTerrain() {
    m_stop = true;
    m_busy = true;  // wakes it
    m_busy.notify_one();
    m_thread.join();
}

bool GrowingTerrain::update() {
    if (m_busy) return false;
    const bool changed = std::exchange(m_changed, false);
    if (changed) std::swap(m_shown, m_next);
    m_shownStage = m_terrain.stage();
    if (m_growing || !m_changes.empty() || m_followed) {
        m_nextChanges = std::exchange(m_changes, {});
        m_nextFollowed = std::exchange(m_followed, std::nullopt);
        m_busy = true;
        m_busy.notify_one();
    }
    return changed;
}

void GrowingTerrain::apply(const GeneratorSettings& settings) {
    m_followed.reset();
    m_changes.push_back([settings](Terrain& terrain) { terrain.apply(settings); });
}

void GrowingTerrain::restore(const GeneratorSettings& settings, unsigned seed) {
    m_seed = seed;
    m_followed.reset();
    m_changes.push_back([settings, seed](Terrain& terrain) { terrain.restore(settings, seed); });
}

void GrowingTerrain::reset() {
    m_seed = std::random_device{}();
    m_changes.push_back([seed = m_seed](Terrain& terrain) { terrain.reset(seed); });
}

float GrowingTerrain::heightAt(float x, float y) const {
    const long column = std::lround(x / width() * (columns() - 1)), row = std::lround(y / depth() * (rows() - 1));
    if (column < 0 || row < 0 || column >= long(columns()) || row >= long(rows())) return 0;
    return m_shown.heights[size_t(row) * columns() + size_t(column)];
}

void GrowingTerrain::work() {
    while (true) {
        m_busy.wait(false);
        if (m_stop) return;
        step();
        // The destructor may have set this again already, but then it has also set m_stop.
        m_busy = false;
        if (m_stop) return;
    }
}

void GrowingTerrain::step() {
    m_changed = !m_nextChanges.empty();
    for (const auto& change : m_nextChanges) change(m_terrain);
    if (m_nextFollowed && m_terrain.appliesAtOnce(*m_nextFollowed)) {
        m_terrain.apply(*m_nextFollowed);
        m_changed = true;
    }
    m_growing = m_terrain.update();
    m_changed |= m_terrain.changed();
    if (m_changed) fillMaps();
}

void GrowingTerrain::fillMaps() {
    m_next.heights = m_terrain.heights();
    m_next.highest = *std::max_element(m_next.heights.begin(), m_next.heights.end());
    m_next.windDirection = m_terrain.windDirection();
    m_next.sandy = m_terrain.sandy();
    m_lighting.bake(m_terrain, m_next.light);
    m_terrain.describeGround(m_next.ground);
    m_terrain.describeIce(m_next.ice);
    m_terrain.describeLandmarks(m_next.landmarks);
}
