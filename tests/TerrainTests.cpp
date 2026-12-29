// Checks that a terrain depends on nothing but its size, seed and settings: not on how fast it grew, nor on what
// the settings were before. "run.bat test" builds and runs it.
#include "GrowingTerrain.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <future>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace {
using Settings = GeneratorSettings;
using Method = Settings::Method;
using Change = std::function<void(Settings&)>;

constexpr const char* kNames[] = {"Faults", "Noise", "Ridges", "Rivers", "Colonization", "Dunes"};
constexpr unsigned kSeed = 11;
constexpr float kWidth = 0.6f, kDepth = 0.45f;  // metres
constexpr int kAll = 1 << 30;

struct Size { float width = kWidth, depth = kDepth; };

// Grows a terrain until it is finished, or for this many changes. False if it never finishes, or if what it says about
// its progress is wrong.
bool grow(Terrain& terrain, int changes = kAll) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(2);
    while (changes > 0) {
        const bool more = terrain.update();
        if (terrain.changed()) --changes;
        else std::this_thread::yield();
        const auto stage = terrain.stage();
        if ((stage && !more) || (stage && stage->done && !(*stage->done >= 0 && *stage->done <= 1))) return false;
        if (!more) return true;
        if (std::chrono::steady_clock::now() > end) return false;
    }
    return true;
}

// Everything that can be seen of a terrain.
struct Result {
    std::vector<float> heights;
    std::vector<uint32_t> ground, landmarks, ice;
    explicit Result(const Terrain& t) : heights(t.heights()) {
        t.describeGround(ground);
        t.describeLandmarks(landmarks);
        t.describeIce(ice);
    }
};

class Tests {
public:
    explicit Tests(Method method) : m_name(kNames[int(method)]) {
        m_usual.method = method;
        m_usual.dunes.keepBlowing = false;
        m_usual.speed = 20;
        // Enough to tell the difference, but quick.
        m_usual.faults.steps = 100;
        m_usual.rivers.age = m_usual.dunes.age = 0.3f;
        m_usual.erosion = 0.3f;
        m_usual.glaciers.length = 0.2f;
    }

    std::vector<std::string> run() {
        const bool sandy = m_usual.method == Method::Dunes;
        const Change nothing = [](Settings&) {}, landmarks = [](Settings& s) { s.landmarks.volcanoes = 1; s.landmarks.craters = 2; }, glaciers = [](Settings& s) { s.glaciers.on = true; };
        const Change everything = [&](Settings& s) { landmarks(s); glaciers(s); };

        speeds("speed", everything);
        change("height", nothing, [](Settings& s) { s.height = 1.3f; });
        change("border", nothing, [](Settings& s) { s.border = 0.4f; });
        change("narrowest border", nothing, [](Settings& s) { s.border = 0.08f; });
        change("height and border", nothing, [](Settings& s) { s.height = 0.7f; s.border = 0.4f; });
        change("other generator", [&](Settings& s) { s.method = Method((int(s.method) + 1) % 6); }, nothing);
        if (sandy) {
            change("longer dunes", nothing, [](Settings& s) { s.dunes.age = 0.5f; });
        } else {
            change("more rain", nothing, [](Settings& s) { s.erosion = 0.6f; });
            change("less rain", nothing, [](Settings& s) { s.erosion = 0.1f; });
            change("landmarks", nothing, landmarks);
            change("landmarks taken away", landmarks, nothing);
            change("landmarks and height", landmarks, [](Settings& s) { s.height = 0.7f; });
            change("glaciers", nothing, glaciers);
            change("glaciers taken away", glaciers, nothing);
            change("glaciers, height and border", glaciers, [](Settings& s) { s.height = 0.7f; s.border = 0.4f; });
            change("glaciers under landmarks", glaciers, everything);
            change("everything taken away", everything, [](Settings& s) { s.height = 1.3f; s.erosion = 0; });
        }
        reset(everything);
        background(everything);
        for (Size size : {Size{0.15f, 0.15f}, Size{0.15f, 1.0f}}) sound(size, everything);
        return m_failures;
    }

private:
    Settings with(const Change& change) const {
        Settings settings = m_usual;
        change(settings);
        return settings;
    }

    void fail(const std::string& test, const std::string& reason) { m_failures.push_back(m_name + ", " + test + ": " + reason); }

    void finish(const std::string& test, Terrain& terrain) {
        if (!grow(terrain)) fail(test, "never finished, or had impossible progress");
        const std::vector<float>& heights = terrain.heights();
        if (!std::all_of(heights.begin(), heights.end(), [](float h) { return h > -1e-6f && h < 10; })) fail(test, "impossible heights");
        if (*std::max_element(heights.begin(), heights.end()) < 0.001f) fail(test, "flat");
    }

    void compare(const std::string& test, const Terrain& terrain, const Terrain& fresh) {
        const Result a(terrain), b(fresh);
        float most = 0;
        for (size_t i = 0; i < a.heights.size(); ++i) most = std::max(most, std::abs(a.heights[i] - b.heights[i]));
        if (most != 0) fail(test, "heights differ by up to " + std::to_string(most * 1000) + " mm");
        if (a.ground != b.ground) fail(test, "the marks on the ground differ");
        if (a.landmarks != b.landmarks) fail(test, "the marks of the landmarks differ");
        if (a.ice != b.ice) fail(test, "the marks of the glaciers differ");
    }

    void speeds(const std::string& test, const Change& settings) {
        Settings slowly = with(settings);
        slowly.speed = 1;
        Terrain slow(kWidth, kDepth, slowly, kSeed), quick(kWidth, kDepth, with(settings), kSeed);
        finish(test, slow);
        finish(test, quick);
        compare(test, slow, quick);
    }

    // Changing the settings, once finished or while growing, has to give the same as starting with them.
    void change(const std::string& test, const Change& before, const Change& after) {
        Terrain fresh(kWidth, kDepth, with(after), kSeed);
        finish(test, fresh);
        for (int changes : {kAll, 1, 7}) {
            const std::string when = test + (changes == kAll ? "" : ", after " + std::to_string(changes) + " changes");
            Terrain terrain(kWidth, kDepth, with(before), kSeed);
            grow(terrain, changes);
            terrain.apply(with(after));
            finish(when, terrain);
            compare(when, terrain, fresh);
        }
    }

    // In the background, changes can come at any time, and the terrain has to end up like one that had the last ones
    // from the start.
    void background(const Change& settings) {
        const Settings taller = with([](Settings& s) { s.height = 1.3f; }), last = with(settings);
        Terrain fresh(kWidth, kDepth, last, kSeed);
        finish("background", fresh);
        const Result expected(fresh);
        std::vector<uint32_t> light;
        TerrainLighting().bake(fresh, light);

        GrowingTerrain terrain(kWidth, kDepth, m_usual, kSeed);
        auto run = [&](int frames) {
            for (; frames > 0; --frames, std::this_thread::sleep_for(std::chrono::milliseconds(1))) terrain.update();
        };
        auto right = [&] {
            const GrowingTerrain::Maps& maps = terrain.maps();
            return !terrain.stage() && maps.heights == expected.heights && maps.light == light && maps.ground == expected.ground &&
                   maps.landmarks == expected.landmarks && maps.ice == expected.ice;
        };
        run(20);
        terrain.follow(taller);
        run(3);
        terrain.reset();
        if (terrain.seed() == kSeed) fail("background", "the seed stayed the same");
        run(5);
        terrain.restore(taller, kSeed);
        terrain.follow(with([](Settings& s) { s.border = 0.4f; }));
        terrain.apply(last);
        const auto end = std::chrono::steady_clock::now() + std::chrono::minutes(1);
        while (!right() && std::chrono::steady_clock::now() < end) run(1);
        run(50);
        if (!right()) fail("background", "differs from a terrain that had these settings from the start");
    }

    // Growing again gives another terrain, which its new seed describes completely.
    void reset(const Change& settings) {
        Terrain terrain(kWidth, kDepth, with(settings), kSeed);
        grow(terrain, 5);
        terrain.reset(kSeed + 1);
        finish("reset", terrain);
        Terrain fresh(kWidth, kDepth, with(settings), kSeed + 1);
        finish("reset", fresh);
        compare("reset", terrain, fresh);

        // Undoing brings back the same terrain, with its settings too.
        Terrain first(kWidth, kDepth, m_usual, kSeed);
        finish("restore", first);
        terrain.restore(m_usual, kSeed);
        finish("restore", terrain);
        compare("restore", terrain, first);
    }

    void sound(Size size, const Change& settings) {
        Terrain terrain(size.width, size.depth, with(settings), kSeed);
        finish("size " + std::to_string(size.width) + " x " + std::to_string(size.depth), terrain);
    }

    std::string m_name;
    Settings m_usual;
    std::vector<std::string> m_failures;
};
}

int main() {
    const auto start = std::chrono::steady_clock::now();
    std::vector<std::future<std::vector<std::string>>> results;
    for (int method = 0; method < int(std::size(kNames)); ++method)
        results.push_back(std::async(std::launch::async, [method] { return Tests(Method(method)).run(); }));
    size_t failures = 0;
    for (auto& result : results)
        for (const std::string& failure : result.get()) {
            std::printf("FAILED: %s\n", failure.c_str());
            ++failures;
        }
    std::printf("%s after %.0f s\n", failures ? (std::to_string(failures) + " failures").c_str() : "All terrain tests passed",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    return failures ? 1 : 0;
}
