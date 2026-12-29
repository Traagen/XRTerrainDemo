#include "Terrain.h"
#include "RidgedNoise.h"
#include "SmoothNoise.h"
#include "SpectralNoise.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <tuple>

namespace {
constexpr float kPi = 3.14159265f;
constexpr float kAmplitude = 0.005f;  // metres that the largest faults move the ground, for a side of kUsualSide
// Terrains with a shorter side of about this looked right with the original's fixed values. Others
// are scaled to match: their height with their shorter side, and their samples to a similar number.
constexpr float kUsualSide = 1.75f;
constexpr float kMaxSpacing = 0.01f, kSamplesAcross = 150, kSmallGrid = 40'000;
constexpr float kUsualPeak = 0.3f;     // metres, for a side of kUsualSide
constexpr unsigned kNoiseSteps = 240;  // only for the animation, because the noise has no steps of its own
constexpr float kRainPerSample = 0.7f;  // drops, for the usual erosion
constexpr float kDuneHeight = 1.15f;     // compared to real dunes of the same width
constexpr float kRainAfterRivers = 0.3f, kRainOnBranches = 0.5f;  // parts of the usual
constexpr float kBroadReach = 0.08f;    // parts of the shorter side that the ground is averaged over to tell high from low
constexpr float kFrameBudget = 0.004f;  // seconds for extra steps

float spacing(float width, float depth) {
    return std::min(kMaxSpacing, std::max(std::min(width, depth) / kSamplesAcross, std::sqrt(width * depth / kSmallGrid)));
}

struct Hit { float x, y, along, alongOther; };

// Intersects the infinite lines through p1-p2 and p3-p4. Returns false if they are parallel.
bool intersect(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, Hit& hit) {
    const float denom = (y4 - y3) * (x2 - x1) - (x4 - x3) * (y2 - y1);
    if (denom == 0) return false;
    hit.along = ((x4 - x3) * (y1 - y3) - (y4 - y3) * (x1 - x3)) / denom;
    hit.alongOther = ((x2 - x1) * (y1 - y3) - (y2 - y1) * (x1 - x3)) / denom;
    hit.x = x1 + hit.along * (x2 - x1);
    hit.y = y1 + hit.along * (y2 - y1);
    return true;
}
}

Terrain::Terrain(float widthMetres, float depthMetres, const GeneratorSettings& settings, unsigned seed)
    : m_width(widthMetres), m_depth(depthMetres), m_sizeScale(std::min(widthMetres, depthMetres) / kUsualSide),
      m_columns(unsigned(std::lround(widthMetres / spacing(widthMetres, depthMetres))) + 1),
      m_rows(unsigned(std::lround(depthMetres / spacing(widthMetres, depthMetres))) + 1),
      m_settings(settings), m_grown(size_t(m_columns) * m_rows, 0.0f), m_heights(m_grown), m_shown(m_grown), m_seed(seed) {
    makeUnevenness();
}

bool Terrain::update() {
    m_changed = growing();
    if (!m_changed) return false;
    advance();
    if (m_changed) show();
    return true;
}

void Terrain::advance() {
    if (sandy()) {
        if (!m_dunes) m_dunes = std::make_unique<SandDunes>(m_columns, m_rows, SandDunes::Settings{m_settings.sand, m_settings.windDirection, m_settings.windSwing}, m_seed);
        const unsigned started = m_dunes->startedGusts(), wanted = stepCount(), speed = unsigned(m_settings.speed);
        // They only grow quickly at first.
        const unsigned gusts = started < wanted ? std::min(speed * SandDunes::kGustsAtOnce, wanted - started) : m_settings.keepBlowing ? speed : 0;
        m_changed = m_dunes->update(m_grown, kDuneHeight * m_width / (m_columns - 1), gusts);
        m_iteration = m_dunes->gusts();
        if (m_changed) shapeBorder();
        return;
    }
    if (m_iteration >= stepCount()) {
        if (building()) build();
        else if (freezing()) freeze();
        else erode();
        return;
    }
    if (isNoise(m_settings)) {
        m_iteration = std::min(m_iteration + unsigned(m_settings.speed), stepCount());
        evaluateNoise();
        return;
    }
    if (m_settings.method == GeneratorSettings::Method::Rivers) {
        const float unit = kUsualPeak * m_sizeScale;
        if (!m_rivers) {
            const RiverErosion::Settings settings{m_settings.uplift, m_settings.rivers, m_settings.hardness, m_settings.riverValleys, m_settings.steepest};
            m_rivers = std::make_unique<RiverErosion>(m_columns, m_rows, m_width, m_depth, unit, settings, m_seed);
        }
        m_changed = m_rivers->update(m_grown, unit, stepCount(), unsigned(m_settings.speed));
        m_iteration = m_rivers->steps();
        if (m_changed) shapeBorder();
        return;
    }
    if (m_settings.method == GeneratorSettings::Method::Colonization) {
        const float unit = kUsualPeak * m_sizeScale;
        if (!m_ridges) {
            const RidgeGrowth::Settings settings{unsigned(m_settings.summits), m_settings.ridgeSpacing, unsigned(m_settings.spurs), m_settings.cover, m_settings.winding, m_settings.ridgeSlope};
            m_ridges = std::make_unique<RidgeGrowth>(m_columns, m_rows, m_width, m_depth, unit, settings, m_seed);
        }
        m_changed = m_ridges->update(m_grown, unit, unsigned(m_settings.speed));
        if (m_changed) {
            ++m_iteration;
            shapeBorder();
        }
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < int(m_settings.speed); ++i) {
        if (i > 0 && std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count() > kFrameBudget) break;
        if (m_iteration >= stepCount()) break;
        addFaults();
    }
    shapeBorder();
}

unsigned Terrain::stepCount() const {
    switch (m_settings.method) {
    case GeneratorSettings::Method::Noise:
    case GeneratorSettings::Method::Ridges: return kNoiseSteps;
    case GeneratorSettings::Method::Rivers: return unsigned(std::lround(m_settings.riverAge * RiverErosion::kUsualSteps));
    case GeneratorSettings::Method::Colonization: return m_ridges && m_ridges->finished() ? m_iteration : m_iteration + 1;  // it ends when all space is taken
    case GeneratorSettings::Method::Dunes: return unsigned(std::lround(m_settings.duneAge * SandDunes::kUsualGusts));
    default: return unsigned(m_settings.steps);
    }
}

unsigned Terrain::rainCount() const {
    if (sandy()) return 0;
    // The rivers have done most of the work already, and more rain would only fill their valleys.
    const float part = m_settings.method == GeneratorSettings::Method::Rivers ? kRainAfterRivers : m_settings.method == GeneratorSettings::Method::Colonization ? kRainOnBranches : 1;
    return unsigned(std::lround(m_settings.erosion * part * kRainPerSample * m_heights.size() / Erosion::kBatch));
}

std::optional<Terrain::Stage> Terrain::stage() const {
    if (m_iteration < stepCount()) {
        if (m_settings.method == GeneratorSettings::Method::Colonization) return Stage{"Growing ridges", std::nullopt};
        return Stage{sandy() ? "Growing dunes" : "Growing", float(m_iteration) / float(stepCount())};
    }
    if (building()) return Stage{"Adding landmarks", m_landmarks ? m_landmarks->progress() : 0};
    if (freezing()) return Stage{"Ice age", m_glaciers ? m_glaciers->progress() : 0};
    if (m_rain < rainCount()) return Stage{"Raining", float(m_rain) / float(rainCount())};
    return std::nullopt;
}

// No size or amount of lava matters without a volcano, and so on.
Landmarks::Settings Terrain::landmarks(const GeneratorSettings& settings) const {
    if (settings.method == GeneratorSettings::Method::Dunes) return {};
    const unsigned volcanoes = unsigned(settings.volcanoes), craters = unsigned(settings.craters);
    return {volcanoes, volcanoes ? settings.volcanoSize : 0, volcanoes ? settings.lava : 0, craters, craters ? settings.craterSize : 0};
}

void Terrain::build() {
    const float unit = kUsualPeak * m_sizeScale;
    if (!m_landmarks) {
        m_plain = m_grown;
        std::vector<float> heights = m_grown;
        for (float& height : heights) height /= unit;
        m_landmarks = std::make_unique<Landmarks>(std::move(heights), m_columns, m_rows, m_width, m_depth, unit, landmarks(m_settings), m_seed);
    }
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < int(m_settings.speed); ++i) {
        if (i > 0 && std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count() > kFrameBudget) break;
        if (!m_landmarks->step()) break;
    }
    m_landmarks->result(m_grown, unit);
    shapeBorder();
}

void Terrain::freeze() {
    if (!m_glaciers) {
        const GlacialErosion::Settings settings{m_settings.snowLine, m_settings.iceAge, m_settings.quarrying, m_settings.abrasion, m_settings.sliding, m_settings.moraines, m_settings.outwash, m_settings.keepIce};
        m_unfrozen = m_heights;
        m_glaciers = std::make_unique<GlacialErosion>(m_heights, m_columns, m_rows, m_width, m_depth, kUsualPeak * m_sizeScale, settings);
    }
    m_changed = m_glaciers->update(m_heights);
}

void Terrain::erode() {
    if (!m_erosion) {
        m_uneroded = m_heights;
        m_erosion = std::make_unique<Erosion>(m_columns, m_rows, m_width / (m_columns - 1), kUsualPeak * m_sizeScale, m_seed);
        std::vector<uint8_t> covered(m_heights.size(), 0);
        if (m_glaciers) {
            std::vector<uint32_t> ice;
            m_glaciers->describe(ice);
            for (size_t i = 0; i < ice.size(); ++i) covered[i] = uint8_t(ice[i] & 0xff);
        }
        // Lava is too young to have worn away.
        if (m_landmarks)
            for (size_t i = 0; i < covered.size(); ++i) covered[i] |= m_landmarks->lava()[i] > 0.004f;
        m_erosion->protect(std::move(covered));
    }
    const auto start = std::chrono::steady_clock::now();
    do m_erosion->run(m_heights, m_rain++);
    while (m_rain < rainCount() && std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count() < kFrameBudget);
}

void Terrain::undoRain() {
    if (m_erosion) m_heights = m_uneroded;
    m_erosion.reset();
    m_rain = 0;
}

void Terrain::undoErosion() {
    undoRain();
    if (m_glaciers) m_heights = m_unfrozen;
    m_glaciers.reset();
}

void Terrain::undoLandmarks() {
    undoErosion();
    if (!m_landmarks) return;
    m_grown = m_plain;
    m_landmarks.reset();
    shapeBorder();
}

void Terrain::addFaults() {
    // Every step has its own random numbers, so that it keeps them when a setting changes how many are used.
    std::seed_seq seed{m_seed, m_iteration};
    m_random.seed(seed);
    iterateFaultFormation(kAmplitude * m_sizeScale);
    smooth(m_settings.smoothing);
    ++m_iteration;
}

void Terrain::reset() {
    m_seed = std::random_device{}();
    makeUnevenness();
    restart();
}

bool Terrain::restore(const GeneratorSettings& settings, unsigned seed) {
    if (seed == m_seed) return apply(settings);
    m_seed = seed;
    m_settings = settings;
    makeUnevenness();
    restart();
    return finishNoise();
}

void Terrain::show() {
    for (size_t i = 0; i < m_heights.size(); ++i) m_shown[i] = m_heights[i] * m_settings.height;
}

void Terrain::restart() {
    std::fill(m_grown.begin(), m_grown.end(), 0.0f);
    std::fill(m_heights.begin(), m_heights.end(), 0.0f);
    show();
    m_iteration = 0;
    m_erosion.reset();
    m_rain = 0;
    m_glaciers.reset();
    m_noise = nullptr;
    m_rivers.reset();
    m_ridges.reset();
    m_dunes.reset();
    m_landmarks.reset();
}

void Terrain::evaluateNoise() {
    if (!m_noise) {
        if (m_settings.method == GeneratorSettings::Method::Noise) {
            auto noise = std::make_shared<SpectralNoise>(m_columns, m_rows, m_width, m_depth, m_settings.slope, m_settings.features, m_seed);
            m_noise = [noise](float progress, std::vector<float>& grid) { noise->evaluate(progress, grid); };
        } else {
            const RidgedNoise::Settings settings{m_settings.ranges, m_settings.sharpness, m_settings.roughness, m_settings.bend};
            auto noise = std::make_shared<RidgedNoise>(m_columns, m_rows, m_width, m_depth, settings, m_seed);
            m_noise = [noise](float progress, std::vector<float>& grid) { noise->evaluate(progress, grid); };
        }
        m_noise(1, m_grown);
        const auto [low, high] = std::minmax_element(m_grown.begin(), m_grown.end());
        m_noiseLow = *low;
        m_noiseHigh = *high;
    }
    const float progress = float(m_iteration) / kNoiseSteps;
    m_noise(progress, m_grown);
    // Rises from the ground at first, because the noise starts out flat but halfway up.
    const float peak = kUsualPeak * m_sizeScale * std::min(progress * 3, 1.0f);
    const float valleys = m_settings.method == GeneratorSettings::Method::Noise ? m_settings.valleys : m_settings.ridgeValleys;
    for (float& height : m_grown) height = peak * std::pow(std::clamp((height - m_noiseLow) / (m_noiseHigh - m_noiseLow), 0.0f, 1.0f), valleys);
    shapeBorder();
}

// Brings the ground down to 0 at the border. High ground starts further in, so that it doesn't end in a wall, while
// low ground stays as it is until close to the border. The strip isn't equally wide everywhere, which hides its shape.
void Terrain::shapeBorder() {
    const unsigned w = m_columns, h = m_rows;
    const float side = float(std::min(w, h) - 1);
    // The heights without their details: averages over a square, twice.
    m_broad = m_grown;
    const int reach = std::max(int(side * kBroadReach), 1);
    auto average = [&](size_t start, size_t step, int count) {
        m_line.resize(count);
        for (int i = 0; i < count; ++i) m_line[i] = m_broad[start + i * step];
        auto at = [&](int i) { return m_line[std::clamp(i, 0, count - 1)]; };
        float sum = 0;
        for (int i = -reach; i <= reach; ++i) sum += at(i);
        for (int i = 0; i < count; ++i) {
            m_broad[start + i * step] = sum / (2 * reach + 1);
            sum += at(i + reach + 1) - at(i - reach);
        }
    };
    for (int pass = 0; pass < 2; ++pass) {
        for (unsigned y = 0; y < h; ++y) average(size_t(y) * w, 1, int(w));
        for (unsigned x = 0; x < w; ++x) average(x, w, int(h));
    }
    auto smooth = [](float t) { t = std::min(t, 1.0f); return t * t * (3 - 2 * t); };
    const float high = kUsualPeak * m_sizeScale * 0.65f;
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x) {
            const size_t i = size_t(y) * w + x;
            const float part = m_settings.border * (0.35f + std::clamp(m_broad[i] / high, 0.0f, 2.0f)) * (1 + 0.45f * m_uneven[i]);
            // Never quite reaches the middle, which keeps its height.
            const float over = part * part * 4, width = side * part / std::sqrt(std::sqrt(1 + over * over));
            // Each side on its own, so that corners don't lose more than they have to.
            m_heights[i] = m_grown[i] * smooth(std::min(x, w - 1 - x) / width) * smooth(std::min(y, h - 1 - y) / width);
        }
}

// Smooth random bumps of three sizes.
void Terrain::makeUnevenness() {
    std::seed_seq seed{m_seed, 0xb04de4u};
    std::mt19937 random(seed);
    m_uneven.assign(m_heights.size(), 0.0f);
    float strength = 0.8f, cell = (std::min(m_columns, m_rows) - 1) * 0.3f;
    for (int size = 0; size < 3; ++size, strength /= 2, cell /= 2) addBumps(m_uneven, m_columns, m_rows, cell, strength, random);
}

// The height only matters for what is shown.
bool Terrain::needsRestart(const GeneratorSettings& settings) const {
    GeneratorSettings before = m_settings;
    before.height = settings.height;
    before.speed = settings.speed;
    before.erosion = settings.erosion;
    before.border = settings.border;
    before.glaciers = settings.glaciers;
    before.keepIce = settings.keepIce;
    before.volcanoes = settings.volcanoes;
    before.craters = settings.craters;
    before.volcanoSize = settings.volcanoSize;
    before.lava = settings.lava;
    before.craterSize = settings.craterSize;
    before.lavaGlow = settings.lavaGlow;
    before.snowLine = settings.snowLine;
    before.iceAge = settings.iceAge;
    before.quarrying = settings.quarrying;
    before.abrasion = settings.abrasion;
    before.sliding = settings.sliding;
    before.moraines = settings.moraines;
    before.outwash = settings.outwash;
    // Fewer or more steps only matter from here on, unless there are already too many.
    if (m_iteration <= unsigned(settings.steps)) before.steps = settings.steps;
    if (!m_rivers || m_rivers->startedSteps() <= unsigned(std::lround(settings.riverAge * RiverErosion::kUsualSteps))) before.riverAge = settings.riverAge;
    if (!m_dunes || m_dunes->startedGusts() <= unsigned(std::lround(settings.duneAge * SandDunes::kUsualGusts))) before.duneAge = settings.duneAge;
    before.keepBlowing = settings.keepBlowing;
    return !(before == settings);
}

// Whether the ice age has to start over, from the terrain's first shape.
bool Terrain::changesGlaciers(const GeneratorSettings& settings) const {
    auto choices = [](const GeneratorSettings& s) { return std::tuple(s.keepIce, s.snowLine, s.iceAge, s.quarrying, s.abrasion, s.sliding, s.moraines, s.outwash); };
    return settings.glaciers != m_settings.glaciers || (settings.glaciers && choices(settings) != choices(m_settings));
}

bool Terrain::appliesAtOnce(const GeneratorSettings& settings) const {
    if (!needsRestart(settings)) return !changesGlaciers(settings) && landmarks(settings) == landmarks(m_settings);
    return isNoise(settings) && settings.method == m_settings.method;
}

bool Terrain::finishNoise() {
    if (isNoise(m_settings)) {
        undoLandmarks();
        m_iteration = kNoiseSteps;
        evaluateNoise();
        show();
    }
    return growing();
}

bool Terrain::apply(const GeneratorSettings& settings) {
    const bool restarts = needsRestart(settings), atOnce = appliesAtOnce(settings);
    if (restarts && atOnce) {
        auto choices = [](const GeneratorSettings& s) { return std::tuple(s.slope, s.features, s.ranges, s.sharpness, s.roughness, s.bend); };
        if (choices(settings) != choices(m_settings)) m_noise = nullptr;
        m_settings = settings;
        return finishNoise();
    }
    const bool rebuilds = landmarks(settings) != landmarks(m_settings), refreezes = changesGlaciers(settings), reshapes = settings.border != m_settings.border;
    m_settings = settings;
    if (!restarts) {
        // More rain can simply follow, but it can't be taken back, nor can anything that comes before it change.
        if (rebuilds || m_iteration < stepCount()) undoLandmarks();
        else if (refreezes || reshapes) undoErosion();
        else if (m_rain > rainCount()) undoRain();
        if (reshapes) shapeBorder();
        show();
    } else {
        restart();
    }
    return growing();
}

void Terrain::describeGround(std::vector<uint32_t>& texels) const {
    if (m_erosion) m_erosion->describe(texels);
    else texels.assign(m_heights.size(), 0);
    if (m_dunes)
        for (size_t i = 0; i < texels.size(); ++i) texels[i] = uint32_t(m_dunes->bare()[i] * 255);
    if (m_rivers)
        for (size_t i = 0; i < texels.size(); ++i) {
            const uint32_t water = uint32_t(m_rivers->water()[i] * 200);
            texels[i] = (texels[i] & 0xff00ffff) | std::max(water, texels[i] >> 16 & 0xff) << 16;
        }
}

void Terrain::describeLandmarks(std::vector<uint32_t>& texels) const {
    if (m_landmarks) m_landmarks->describe(m_settings.lavaGlow, texels);
    else texels.assign(m_heights.size(), 0);
}

void Terrain::describeIce(std::vector<uint32_t>& texels) const {
    if (m_glaciers) m_glaciers->describe(texels);
    else texels.assign(m_heights.size(), 0);
}

float Terrain::maxHeight() const { return *std::max_element(m_shown.begin(), m_shown.end()); }

float Terrain::heightAt(float x, float y) const {
    const long column = std::lround(x / m_width * (m_columns - 1)), row = std::lround(y / m_depth * (m_rows - 1));
    if (column < 0 || row < 0 || column >= long(m_columns) || row >= long(m_rows)) return 0;
    return m_shown[size_t(row) * m_columns + size_t(column)];
}

// Each fault starts on its parent's line and runs until it meets the border or an older fault.
void Terrain::buildFaultTree() {
    auto& tree = m_faults;
    tree.resize((size_t(1) << int(m_settings.levels)) - 1);
    const float right = float(m_columns - 1), top = float(m_rows - 1);
    std::uniform_real_distribution<float> distX(0, right), distY(0, top);
    std::uniform_real_distribution<float> distAlong(0.25f, 0.75f);
    std::uniform_real_distribution<float> distAngle(-m_settings.spread * kPi / 180, m_settings.spread * kPi / 180);

    tree[0].start = {distX(m_random), distY(m_random)};
    tree[0].end = {distX(m_random), distY(m_random)};

    for (unsigned i = 1; i < tree.size(); ++i) {
        const unsigned parentIndex = (i - 1) / 2;
        const Fault& parent = tree[parentIndex];
        const float dx = parent.end.x - parent.start.x, dy = parent.end.y - parent.start.y;
        const float t = distAlong(m_random);
        const float x = parent.start.x + t * dx, y = parent.start.y + t * dy;

        // Head away from the parent, roughly perpendicular.
        const float side = (i & 1) ? 1.0f : -1.0f;  // odd indices are left children
        const float lx = -dy * side, ly = dx * side;
        const float theta = distAngle(m_random);
        float x2 = x + lx * std::cos(theta) - ly * std::sin(theta);
        float y2 = y + lx * std::sin(theta) + ly * std::cos(theta);

        Hit hit;
        // The first border may lengthen the segment; everything after can only clip it.
        if (intersect(x, y, x2, y2, 0, 0, right, 0, hit) && hit.along > 0) { x2 = hit.x; y2 = hit.y; }
        auto clip = [&](float ax, float ay, float bx, float by) {
            if (intersect(x, y, x2, y2, ax, ay, bx, by, hit) && hit.along > 0 && hit.along < 1 &&
                hit.alongOther > 0 && hit.alongOther < 1) { x2 = hit.x; y2 = hit.y; }
        };
        clip(right, 0, right, top);
        clip(right, top, 0, top);
        clip(0, top, 0, 0);
        for (unsigned a = parentIndex; a > 0;) {
            a = (a - 1) / 2;
            clip(tree[a].start.x, tree[a].start.y, tree[a].end.x, tree[a].end.y);
        }
        tree[i] = {{x, y}, {x2, y2}};
    }
}

void Terrain::iterateFaultFormation(float amplitude) {
    buildFaultTree();
    const int levels = int(m_settings.levels);

    for (unsigned y = 0; y < m_rows; ++y)
        for (unsigned x = 0; x < m_columns; ++x) {
            size_t node = 0;
            float amp = amplitude, h = 0;
            for (int d = 0; d < levels; ++d, amp *= m_settings.detail) {
                const Fault& f = m_faults[node];
                const bool right = (x - f.start.x) * (f.end.y - f.start.y) - (f.end.x - f.start.x) * (y - f.start.y) > 0;
                h += right ? amp : -amp;
                node = 2 * node + (right ? 2 : 1);
            }
            float& height = m_grown[size_t(y) * m_columns + x];
            height = std::max(0.0f, height + h);
        }
}

// A low-pass filter run in both directions along every row, then every column.
void Terrain::smooth(float filter) {
    auto pass = [&](size_t start, ptrdiff_t step, unsigned count) {
        float prev = m_grown[start];
        size_t at = start;
        for (unsigned i = 0; i < count; ++i) {
            at += step;
            prev = m_grown[at] = filter * prev + (1 - filter) * m_grown[at];
        }
    };
    const ptrdiff_t w = m_columns;
    for (unsigned y = 1; y + 1 < m_rows; ++y) {
        pass(y * w, 1, m_columns - 2);
        pass(y * w + w - 1, -1, m_columns - 2);
    }
    for (unsigned x = 1; x + 1 < m_columns; ++x) {
        pass(x, w, m_rows - 2);
        pass(x + w * (m_rows - 1), -w, m_rows - 2);
    }
}
