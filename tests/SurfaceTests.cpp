// Checks where a terrain would go on tables in invented rooms, above all that it covers a pool table up to the outside
// of its rails. "run.bat test" builds and runs it. "SurfaceTests room.xrm ..." shows what it finds in recordings from
// the headset instead. "--pictures folder" also draws the invented rooms, and saves them like recordings. "--seed number"
// uses other random numbers, for a closer look at how reliable it is.
#include "SimulatedRoom.h"
#include "SurfaceFinder.h"
#include "Terrain.h"
#include "XrMath.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

void logLine(const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    vprintf(format, arguments);
    va_end(arguments);
}

namespace {
using Room = SimulatedRoom;

struct Table {
    const char* name;
    float length, width;       // of the cloth between the cushions, in metres
    float rail;                // from there to the outside
    float bed = 0.76f, rim = 0.042f;  // height of the cloth, and of the rails above it
    float pocket = 0.065f;     // radius
};
constexpr Table kBar{"7 ft pool table", 1.98f, 0.99f, 0.14f}, kEight{"8 ft pool table", 2.24f, 1.12f, 0.15f}, kNine{"9 ft pool table", 2.54f, 1.27f, 0.18f, 0.77f},
    kSnooker{"12 ft snooker table", 3.569f, 1.778f, 0.14f, 0.81f, 0.038f, 0.05f}, kWide{"12 ft snooker table with wide rails", 3.569f, 1.778f, 0.165f, 0.81f, 0.038f, 0.05f},
    kNarrow{"table with narrow rails", 2.24f, 1.12f, 0.10f, 0.76f, 0.036f};

// The long side is along x.
Room::Distance make(const Table& t) {
    const float length = t.length + 2 * t.rail, width = t.width + 2 * t.rail, top = t.bed + t.rim;
    std::vector<Room::Distance> parts{
        Room::cut(Room::box({0, top - 0.1f, 0}, {length, 0.2f, width}, 0, 0.012f), Room::box({0, t.bed + 0.5f, 0}, {t.length, 1, t.width}))};
    for (float x : {-1.0f, 0.0f, 1.0f})
        for (float z : {-1.0f, 1.0f}) {
            const float out = x == 0 ? 0.045f : 0.015f;  // further into the rail in the middle
            parts[0] = Room::cut(parts[0], Room::cylinder({x * (t.length / 2 + out), t.bed - 0.14f, z * (t.width / 2 + out)}, t.pocket, 1));
            parts.push_back(Room::box({x * (length / 2 - 0.25f), t.bed / 2 - 0.05f, z * (width / 2 - 0.2f)}, {0.16f, t.bed - 0.1f, 0.16f}));
        }
    return Room::together(parts);
}

// A rectangle in the room, with its long side turned from x.
struct Place { float x = 0, z = 0, degrees = 0, length = 0, width = 0, height = 0; };

struct Scene {
    std::string name;
    Room room;
    std::vector<Room::View> views;
    std::vector<Place> whole;     // tables to cover up to their outside, from wherever one points at them
    std::vector<XrVector3f> other;  // points on other things, whose surface must stay as it is found without any tables
    float reach = 3.2f;
    bool partly = false;          // too little of it can be seen to be sure, so the table may be left as it is found, but not be wrong
};

Place outside(const Table& t, float x = 0, float z = 0, float degrees = 0) { return {x, z, degrees, t.length + 2 * t.rail, t.width + 2 * t.rail, t.bed + t.rim}; }

Scene hall(const Table& t, float degrees, float from = 0, float to = 1) {
    Scene s;
    s.name = t.name + std::string(" at ") + std::to_string(int(degrees)) + " degrees";
    s.room.addFloor();
    s.room.add(Room::place(make(t), 0, 0, degrees));
    s.whole = {outside(t, 0, 0, degrees)};
    s.views = Room::walk(0, 0, s.whole[0].length, s.whole[0].width, degrees, 0.7f, from, to);
    return s;
}

std::vector<Scene> scenes() {
    std::vector<Scene> all;
    for (const Table& t : {kBar, kEight, kNine, kSnooker, kWide, kNarrow})
        for (float degrees : {0.0f, 28.0f}) all.push_back(hall(t, degrees));

    all.push_back(hall(kNine, 47));
    all.back().name += ", racked balls, a cue on the rail and a lamp";
    auto on = [&](Room::Distance thing) { all.back().room.add(Room::place(std::move(thing), 0, 0, 47)); };
    for (int row = 0; row < 5; ++row)
        for (int i = 0; i <= row; ++i) on(Room::ball({0.6f + row * 0.05f, kNine.bed + 0.028f, (i - row * 0.5f) * 0.057f}, 0.0285f));
    on(Room::ball({-0.7f, kNine.bed + 0.028f, 0.2f}, 0.0285f));
    on(Room::box({-0.3f, kNine.bed + 0.055f, 0.6f}, {1.4f, 0.025f, 0.025f}, 24));
    on(Room::box({0, 1.75f, 0}, {1.3f, 0.12f, 0.3f}));

    all.push_back(hall(kEight, 12));
    all.back().name += ", someone leaning on it and a stool with a drink beside it";
    all.back().room.add(Room::place(Room::cylinder({0.5f, 0, 0.98f}, 0.17f, 1.7f), 0, 0, 12));
    all.back().room.add(Room::place(Room::box({0.5f, kEight.bed + 0.09f, 0.7f}, {0.12f, 0.1f, 0.4f}), 0, 0, 12));
    all.back().room.add(Room::place(Room::cylinder({-1.65f, 0, 0.3f}, 0.2f, kEight.bed + kEight.rim), 0, 0, 12));

    all.push_back(hall(kSnooker, 5, 0.05f, 0.45f));
    all.back().name += ", seen from one long side";
    all.back().partly = true;

    all.push_back(hall(kBar, 0));
    all.back().name = "two pool tables, 1.3 m apart";
    all.back().room = {};
    all.back().room.addFloor();
    for (float z : {-1.3f, 1.3f}) all.back().room.add(Room::place(make(kBar), 0, z, 0));
    all.back().whole = {outside(kBar, 0, -1.3f), outside(kBar, 0, 1.3f)};
    all.back().views = Room::walk(0, -1.3f, 2.26f, 1.27f, 0, 0.7f);
    for (const Room::View& v : Room::walk(0, 1.3f, 2.26f, 1.27f, 0, 0.7f)) all.back().views.push_back(v);

    // From here on, nothing has rails.
    auto plain = [&](const char* name, std::vector<XrVector3f> points) {
        Scene s;
        s.name = name;
        s.room.addFloor();
        s.other = std::move(points);
        s.views = Room::walk(0, 0, 1.8f, 0.9f, 0, 0.7f);
        all.push_back(std::move(s));
    };
    auto add = [&](Room::Distance thing) { all.back().room.add(std::move(thing)); };
    plain("plain table", {{0, 0.75f, 0}, {0.6f, 0.75f, -0.15f}});
    add(Room::box({0, 0.73f, 0}, {1.8f, 0.04f, 0.9f}, 20));
    plain("large plain table", {{0, 0.75f, 0}, {1.2f, 0.75f, 0.3f}});
    add(Room::box({0, 0.73f, 0}, {2.8f, 0.04f, 1.3f}, 9));
    plain("floor of a small room", {{0, 0, 0}, {1, 0, 0.8f}});
    for (float side : {-1.0f, 1.0f}) {
        add(Room::box({side * 1.9f, 1.2f, 0}, {0.2f, 2.4f, 3.4f}));
        add(Room::box({0, 1.2f, side * 1.4f}, {4, 2.4f, 0.2f}));
    }
    plain("bed with a duvet", {{0, 0.55f, 0}});
    add(Room::box({0, 0.27f, 0}, {2, 0.5f, 1.6f}, 0, 0.08f));
    add(Room::box({0.75f, 0.55f, 0}, {0.4f, 0.12f, 1.4f}, 0, 0.05f));
    add(Room::box({1.05f, 0.5f, 0}, {0.06f, 1, 1.6f}));
    plain("desk against a wall, with things along its edges", {{0, 0.73f, 0.1f}});
    add(Room::box({0, 0.71f, 0}, {1.8f, 0.04f, 0.9f}));
    add(Room::box({0, 1.2f, -0.55f}, {5, 2.4f, 0.2f}));
    add(Room::box({-0.8f, 0.75f, 0}, {0.18f, 0.05f, 0.7f}));
    add(Room::box({0.75f, 0.76f, 0.1f}, {0.24f, 0.06f, 0.4f}));
    add(Room::box({0, 0.75f, -0.35f}, {1.2f, 0.05f, 0.16f}));
    plain("table with a large tray on it", {{0, 0.75f, 0.39f}});
    add(Room::box({0, 0.73f, 0}, {1.8f, 0.04f, 1.1f}));
    add(Room::cut(Room::box({0, 0.77f, 0}, {0.7f, 0.05f, 0.45f}), Room::box({0, 0.8f, 0}, {0.66f, 0.08f, 0.41f})));
    return all;
}

struct Sight { const char* name; Room::Sight values; };
std::vector<Sight> sights(unsigned firstSeed) {
    std::vector<Sight> all{{"usual", {}}, {"noisy", {}}, {"blurred", {}}, {"coarse", {}}, {"sharp", {}}};
    all[1].values.noise = 0.02f;
    all[1].values.drift = 0.012f;
    all[2].values.blur = 3;
    all[3].values.voxel = 0.07f;
    all[4].values.voxel = 0.03f;
    all[4].values.blur = 0;
    for (size_t i = 0; i < all.size(); ++i) all[i].values.seed = firstSeed + unsigned(i + 1);
    return all;
}

struct Chosen { Place place; const Surface* surface = nullptr; };

// What the app would use if someone pointed here.
std::optional<Chosen> choose(const std::vector<Surface>& surfaces, float x, float z) {
    std::optional<Chosen> best;
    for (const Surface& s : surfaces) {
        const float height = s.pose().position.y;
        if (height > 1.4f || (best && height < best->place.height)) continue;
        const XrVector3f p = transformPoint(rigidInverse(fromPose(s.pose())), {x, height, z});
        if (!s.contains(p.x, p.z)) continue;
        const Surface::Rectangle r = s.fitRectangle(p.x, p.z, Terrain::kMaxArea);
        const XrVector3f centre = transform(s.pose(), {r.x, 0, r.z});
        best = Chosen{{centre.x, centre.z, 2 * std::atan2(s.pose().orientation.y, s.pose().orientation.w) * 180 / float(M_PI), r.width, r.depth, height}, &s};
    }
    return best;
}

std::array<XrVector2f, 4> corners(const Place& p) {
    std::array<XrVector2f, 4> result;
    const float c = std::cos(p.degrees * float(M_PI) / 180), s = std::sin(p.degrees * float(M_PI) / 180);
    for (int i = 0; i < 4; ++i) {
        const float x = (i == 0 || i == 3 ? -0.5f : 0.5f) * p.length, z = (i < 2 ? -0.5f : 0.5f) * p.width;
        result[i] = {p.x + x * c + z * s, p.z + z * c - x * s};
    }
    return result;
}

// How far the corners of one are from the nearest of the other, at most.
float apart(const Place& a, const Place& b) {
    float most = 0;
    for (const auto& [from, to] : {std::pair{corners(a), corners(b)}, std::pair{corners(b), corners(a)}})
        for (const XrVector2f& p : from) {
            float nearest = 1e9f;
            for (const XrVector2f& q : to) nearest = std::min(nearest, std::hypot(p.x - q.x, p.y - q.y));
            most = std::max(most, nearest);
        }
    return most;
}

// The room from above, coloured by height around the one that matters, with the outlines that the headset would show.
void draw(const std::string& path, const std::vector<Submesh>& room, const std::vector<Surface>& surfaces, const std::vector<Place>& truth, const std::vector<Place>& chosen, float middle) {
    constexpr float kScale = 160;
    float left = 1e9f, top = 1e9f, right = -1e9f, bottom = -1e9f;
    struct Shape { float height; XrVector3f corners[3]; float up; };
    std::vector<Shape> shapes;
    for (const Submesh& m : room)
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            Shape s{};
            for (int k = 0; k < 3; ++k) {
                s.corners[k] = transform(m.pose, m.positions[m.indices[i + k]]);
                s.height += s.corners[k].y / 3;
                left = std::min(left, s.corners[k].x); right = std::max(right, s.corners[k].x);
                top = std::min(top, s.corners[k].z); bottom = std::max(bottom, s.corners[k].z);
            }
            s.up = normalize(cross(s.corners[1] - s.corners[0], s.corners[2] - s.corners[0])).y;
            if (s.up > 0.05f && s.height < 1.5f) shapes.push_back(s);
        }
    std::sort(shapes.begin(), shapes.end(), [](const Shape& a, const Shape& b) { return a.height < b.height; });
    std::unique_ptr<FILE, int (*)(FILE*)> file(fopen(path.c_str(), "wb"), fclose);
    if (!file) return;
    FILE* f = file.get();
    fprintf(f, "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%.0f\" height=\"%.0f\" viewBox=\"0 0 %.0f %.0f\"><rect width=\"100%%\" height=\"100%%\" fill=\"#14181c\"/>\n",
            (right - left) * kScale, (bottom - top) * kScale, (right - left) * kScale, (bottom - top) * kScale);
    for (const Shape& s : shapes) {
        const float t = std::clamp((s.height - middle) / 0.06f, -1.0f, 1.0f);  // blue is lower, and orange higher
        const float light = 0.45f + 0.55f * s.up;
        const bool far = std::abs(s.height - middle) > 0.2f;
        const int r = int(light * (far ? 60 : 90 + 150 * std::max(t, 0.0f))), g = int(light * (far ? 66 : 150 - 40 * std::abs(t))), b = int(light * (far ? 74 : 110 + 130 * std::max(-t, 0.0f) - 80 * std::max(t, 0.0f)));
        fprintf(f, "<path fill=\"#%02x%02x%02x\" d=\"", r, g, b);
        for (int k = 0; k < 3; ++k) fprintf(f, "%c%.1f %.1f", k ? 'L' : 'M', (s.corners[k].x - left) * kScale, (s.corners[k].z - top) * kScale);
        fprintf(f, "z\"/>\n");
    }
    auto loop = [&](const auto& points, const char* style) {
        fprintf(f, "<path fill=\"none\" %s d=\"", style);
        bool first = true;
        for (const XrVector2f& p : points) {
            fprintf(f, "%c%.1f %.1f", first ? 'M' : 'L', (p.x - left) * kScale, (p.y - top) * kScale);
            first = false;
        }
        fprintf(f, "z\"/>\n");
    };
    for (const Surface& s : surfaces) {
        if (s.pose().position.y > 1.4f) continue;
        for (Surface::Outline outline : s.outlines()) {
            for (XrVector2f& p : outline) {
                const XrVector3f world = transform(s.pose(), {p.x, 0, p.y});
                p = {world.x, world.z};
            }
            loop(outline, "stroke=\"#4aa3ff\" stroke-width=\"2\"");
        }
    }
    for (const Place& p : truth) loop(corners(p), "stroke=\"#fff\" stroke-width=\"2\" stroke-dasharray=\"7 6\"");
    for (const Place& p : chosen) loop(corners(p), "stroke=\"#7dff9a\" stroke-width=\"3\"");
    fprintf(f, "</svg>\n");
}

struct Report { std::vector<std::string> failures; std::string line; };

std::string print(const char* format, ...) {
    char text[400];
    va_list arguments;
    va_start(arguments, format);
    vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);
    return text;
}

Report check(const Scene& scene, const std::vector<Room::Image>& images, const Sight& sight, const std::string& pictures) {
    Report report;
    const std::vector<Submesh> room = Room::scan(images, sight.values, scene.reach);
    const auto start = std::chrono::steady_clock::now();
    const std::vector<Surface> surfaces = findSurfaces(room);
    const float time = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
    auto fail = [&](const std::string& reason) { report.failures.push_back(scene.name + ", " + sight.name + ": " + reason); };

    constexpr float kMostOff = 0.03f, kMostTooHigh = 0.02f, kMostTooLow = 0.02f;  // metres
    float worst = 0, high = -1, low = 1;
    std::vector<Place> chosen;
    for (const Place& table : scene.whole)
        // In the middle, near each corner, and on a rail.
        for (const auto& [u, v] : {std::pair{0.0f, 0.0f}, {-0.36f, -0.3f}, {0.36f, -0.3f}, {0.36f, 0.3f}, {-0.36f, 0.3f}, {0.2f, 0.47f}}) {
            const float a = table.degrees * float(M_PI) / 180, x = u * table.length, z = v * table.width;
            const auto found = choose(surfaces, table.x + x * std::cos(a) + z * std::sin(a), table.z + z * std::cos(a) - x * std::sin(a));
            if (!found) {
                fail(print("nothing at %.2f, %.2f of the table", u, v));
                continue;
            }
            if (scene.partly && !found->surface->isWhole()) continue;
            if (chosen.empty() || apart(chosen.back(), found->place) > 0.001f) chosen.push_back(found->place);
            const float off = apart(found->place, table), above = found->place.height - table.height;
            worst = std::max(worst, off);
            high = std::max(high, above);
            low = std::min(low, above);
            if (off > kMostOff) fail(print("%.2f x %.2f m instead of %.2f x %.2f m, with a corner %.1f cm off", found->place.length, found->place.width, table.length, table.width, off * 100));
            else if (above > kMostTooHigh || above < -kMostTooLow) fail(print("%.1f cm above the rails", above * 100));
        }
    for (const XrVector3f& p : scene.other) {
        const auto found = choose(surfaces, p.x, p.z);
        if (found) chosen.push_back(found->place);
        if (!found) fail("nothing found");
        else if (found->surface->isWhole()) fail("took it for a table with rails");
        else if (std::abs(found->place.height - p.y) > 0.05f) fail(print("found something at a height of %.2f m instead of %.2f m", found->place.height, p.y));
    }
    if (!pictures.empty()) {
        std::string file = scene.name + "-" + sight.name;
        file.erase(std::remove(file.begin(), file.end(), ','), file.end());
        std::replace(file.begin(), file.end(), ' ', '-');
        if (!saveRoom(pictures + "/" + file + ".xrm", room)) fail("could not save the room");
        draw(pictures + "/" + file + ".svg", room, surfaces, scene.whole, chosen, chosen.empty() ? 0.75f : scene.whole.empty() ? scene.other[0].y : scene.whole[0].height - 0.04f);
    }
    report.line = scene.whole.empty() ? print("%-75s %-8s %5.1f ms", scene.name.c_str(), sight.name, time)
                                      : print("%-75s %-8s %5.1f ms, corners within %5.1f cm, height %+.1f to %+.1f cm", scene.name.c_str(), sight.name, time, worst * 100, low * 100, high * 100);
    return report;
}

// The outline has to ignore the small changes from one scan to the next, but not a better view of the table.
std::string steadiness() {
    const XrPosef pose{{0, 0, 0, 1}, {0, 0.8f, 0}}, nudged{{0, 0, 0, 1}, {0.004f, 0.803f, 0}};
    const std::vector<Surface> old{Surface(pose, 2.5f, 1.4f)};
    std::vector<Surface> same{Surface(nudged, 2.505f, 1.4f)}, grown{Surface(pose, 2.53f, 1.4f)};
    keepUnchanged(same, old);
    keepUnchanged(grown, old);
    if (same[0].bounds().width != 2.5f) return "the outline of a table with rails isn't steady";
    if (grown[0].bounds().width != 2.53f) return "the outline of a table with rails doesn't improve";
    return {};
}

// A recording has to give the same surfaces as the room itself.
std::string recording(const std::vector<Submesh>& room) {
    const std::string path = (std::filesystem::temp_directory_path() / "SurfaceTests.xrm").string();
    std::vector<Submesh> loaded;
    const bool good = saveRoom(path, room) && loadRoom(path, loaded);
    std::error_code ignored;
    std::filesystem::resize_file(path, std::filesystem::file_size(path, ignored) / 2, ignored);
    std::vector<Submesh> half;
    const bool noticed = !loadRoom(path, half);
    std::filesystem::remove(path, ignored);
    if (!good) return "could not save and load a recording";
    if (!noticed) return "half a recording passed for a complete one";
    const std::vector<Surface> before = findSurfaces(room), after = findSurfaces(loaded);
    const bool same = std::equal(before.begin(), before.end(), after.begin(), after.end(), [](const Surface& a, const Surface& b) { return a.area() == b.area(); });
    return same ? "" : "a recording gives other surfaces than the room";
}

int show(const std::string& path) {
    std::vector<Submesh> room;
    if (!loadRoom(path, room)) {
        printf("%s isn't a complete recording\n", path.c_str());
        return 1;
    }
    size_t triangles = 0;
    for (const Submesh& m : room) triangles += m.indices.size() / 3;
    const std::vector<Surface> surfaces = findSurfaces(room);
    printf("%s: %zu triangles\n", path.c_str(), triangles);
    for (const Surface& s : surfaces) printf("  %.2f m2 at a height of %.2f m\n", s.area(), s.pose().position.y);
    const std::string picture = path + ".svg";
    draw(picture, room, surfaces, {}, {}, surfaces.empty() ? 0 : surfaces[0].pose().position.y);
    printf("  drawn in %s\n", picture.c_str());
    return 0;
}
}

int main(int count, char** arguments) {
    std::string pictures;
    unsigned firstSeed = 0;
    std::vector<std::string> recordings;
    for (int i = 1; i < count; ++i) {
        const std::string argument = arguments[i];
        if (argument == "--pictures" && i + 1 < count) pictures = arguments[++i];
        else if (argument == "--seed" && i + 1 < count) firstSeed = unsigned(std::stoul(arguments[++i]));
        else recordings.push_back(argument);
    }
    if (!recordings.empty()) {
        int failures = 0;
        for (const std::string& path : recordings) failures += show(path);
        return failures ? 1 : 0;
    }
    if (!pictures.empty()) std::filesystem::create_directories(pictures);

    const auto start = std::chrono::steady_clock::now();
    const std::vector<Scene> all = scenes();
    const std::vector<Sight> ways = sights(firstSeed);
    std::vector<Report> reports(all.size() * ways.size());
    std::vector<std::vector<Room::Image>> images(all.size());
    // Runs a job for each number below the count, on all processors.
    auto share = [](size_t jobs, const std::function<void(size_t)>& run) {
        std::atomic<size_t> next = 0;
        std::vector<std::future<void>> workers;
        for (unsigned i = 0; i < std::max(1u, std::thread::hardware_concurrency()); ++i)
            workers.push_back(std::async(std::launch::async, [&] {
                for (size_t job; (job = next++) < jobs;) run(job);
            }));
        for (auto& w : workers) w.get();
    };
    share(all.size(), [&](size_t i) { images[i] = all[i].room.look(all[i].views); });
    share(reports.size(), [&](size_t i) { reports[i] = check(all[i / ways.size()], images[i / ways.size()], ways[i % ways.size()], pictures); });
    for (const std::string& failure : {steadiness(), recording(Room::scan(images[0], ways[0].values, all[0].reach))})
        if (!failure.empty()) reports.push_back({{failure}, failure});
    size_t failures = 0;
    for (const Report& r : reports) printf("%s%s\n", r.failures.empty() ? "       " : "WRONG  ", r.line.c_str());
    for (const Report& r : reports)
        for (const std::string& failure : r.failures) {
            printf("FAILED: %s\n", failure.c_str());
            ++failures;
        }
    printf("%s after %.0f s\n", failures ? print("%zu failures", failures).c_str() : "All surface tests passed",
           std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    return failures ? 1 : 0;
}
