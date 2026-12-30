#include "SurfaceFinder.h"
#include "RailedTable.h"
#include "XrMath.h"
#include <algorithm>
#include <tuple>
#include <cmath>
#include <utility>

namespace {
constexpr float kCell = Surface::kCell;
constexpr float kLevelNormal = 0.95f;   // about 18 degrees from vertical
constexpr float kSameHeight = 0.03f;    // samples in one cell this close are the same layer
constexpr float kMaxStep = 0.025f;      // height difference between neighbouring cells of a surface
constexpr float kBin = 0.02f;           // height histogram
constexpr int kWindow = 5;              // bins, so a surface can be uneven by this many
constexpr int kMinCells = 4;            // a surface has room for a square with this many cells a side
constexpr int kMaxGrid = 512;
constexpr float kMinCloth = 0.3f;       // square metres of a level area that can be part of a table with rails
constexpr float kSteady = 0.01f;        // metres that a table with rails has to move or grow before its outline does
constexpr float kTableParts = 0.16f;    // metres above or below the rails, for the cloth, the pockets and what lies there

struct Sample { int x, z; float height; bool used; };

std::vector<Triangle> upwardTriangles(const std::vector<Submesh>& mesh) {
    std::vector<Triangle> triangles;
    std::vector<XrVector3f> points;
    for (const auto& m : mesh) {
        const Mat4 toWorld = fromPose(m.pose);
        points.clear();
        for (const auto& p : m.positions) points.push_back(transformPoint(toWorld, p));
        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            Triangle t{points[m.indices[i]], points[m.indices[i + 1]], points[m.indices[i + 2]], 0};
            t.up = normalize(cross(t.b - t.a, t.c - t.a)).y;
            if (t.up > 0) triangles.push_back(t);
        }
    }
    return triangles;
}

// Level triangles sampled on a horizontal grid. A cell has a sample for each layer above it.
class SampleGrid {
public:
    explicit SampleGrid(const std::vector<Triangle>& triangles) {
        float maxX = -INFINITY, maxZ = -INFINITY;
        for (const auto& t : triangles) {
            if (t.up <= kLevelNormal) continue;
            for (const auto& p : {t.a, t.b, t.c}) {
                left = std::min(left, p.x);
                top = std::min(top, p.z);
                maxX = std::max(maxX, p.x);
                maxZ = std::max(maxZ, p.z);
            }
        }
        if (left > maxX) return;
        columns = std::min(int((maxX - left) / kCell) + 1, kMaxGrid);
        rows = std::min(int((maxZ - top) / kCell) + 1, kMaxGrid);
        for (const auto& t : triangles)
            if (t.up > kLevelNormal) addTriangle(t);

        std::sort(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) {
            return std::tie(a.z, a.x, a.height) < std::tie(b.z, b.x, b.height);
        });
        samples.erase(std::unique(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) {
            return a.x == b.x && a.z == b.z && b.height - a.height < kSameHeight;
        }), samples.end());
        m_first.assign(size_t(columns) * rows + 1, 0);
        for (const auto& s : samples) ++m_first[index(s.x, s.z) + 1];
        for (size_t i = 1; i < m_first.size(); ++i) m_first[i] += m_first[i - 1];
    }

    // Calls visit(sample index) for each layer of a cell.
    template <typename F>
    void forCell(int x, int z, F visit) const {
        if (x < 0 || z < 0 || x >= columns || z >= rows) return;
        for (int i = m_first[index(x, z)]; i < m_first[index(x, z) + 1]; ++i) visit(i);
    }

    float left = INFINITY, top = INFINITY;
    int columns = 0, rows = 0;
    std::vector<Sample> samples;

private:
    size_t index(int x, int z) const { return size_t(z) * columns + x; }

    void addTriangle(const Triangle& t) {
        const auto [x0, x1] = std::minmax({t.a.x, t.b.x, t.c.x});
        const auto [z0, z1] = std::minmax({t.a.z, t.b.z, t.c.z});
        const float area = (t.b.x - t.a.x) * (t.c.z - t.a.z) - (t.c.x - t.a.x) * (t.b.z - t.a.z);
        if (std::abs(area) < 1e-9f) return;
        for (int z = std::max(0, int((z0 - top) / kCell)); z <= std::min(rows - 1, int((z1 - top) / kCell)); ++z)
            for (int x = std::max(0, int((x0 - left) / kCell)); x <= std::min(columns - 1, int((x1 - left) / kCell)); ++x) {
                const float px = left + (x + 0.5f) * kCell - t.a.x, pz = top + (z + 0.5f) * kCell - t.a.z;
                const float v = (px * (t.c.z - t.a.z) - (t.c.x - t.a.x) * pz) / area;
                const float w = ((t.b.x - t.a.x) * pz - px * (t.b.z - t.a.z)) / area;
                if (v < 0 || w < 0 || v + w > 1) continue;
                samples.push_back({x, z, t.a.y + v * (t.b.y - t.a.y) + w * (t.c.y - t.a.y), false});
            }
    }

    std::vector<int> m_first;
};

// Replaces the parts of each table with rails by the whole table. The surfaces go from large to small.
void joinTables(std::vector<Surface>& surfaces, const std::vector<Triangle>& triangles, float floor) {
    std::vector<Surface> tables;
    auto isPart = [&](const Surface& s) {
        const Surface::Rectangle bounds = s.bounds();
        const XrVector3f middle = transform(s.pose(), {bounds.x, 0, bounds.z});
        return std::any_of(tables.begin(), tables.end(), [&](const Surface& table) {
            const XrVector3f p = transformPoint(rigidInverse(fromPose(table.pose())), middle);
            return std::abs(p.y) < kTableParts && table.contains(p.x, p.z);
        });
    };
    for (const Surface& s : surfaces) {
        if (s.area() < kMinCloth || isPart(s)) continue;
        if (auto table = findRails(s, triangles, floor)) tables.push_back(std::move(*table));
    }
    surfaces.erase(std::remove_if(surfaces.begin(), surfaces.end(), isPart), surfaces.end());
    surfaces.insert(surfaces.end(), tables.begin(), tables.end());
}

// Turns connected samples into a surface whose grid lines up with its sides.
// Returns false if it is too small.
bool makeSurface(const SampleGrid& grid, const std::vector<int>& region, std::vector<Surface>& surfaces) {
    std::vector<bool> inside(size_t(grid.columns) * grid.rows);
    float height = 0;
    for (int i : region) {
        const Sample& s = grid.samples[i];
        inside[size_t(s.z) * grid.columns + s.x] = true;
        height += s.height / region.size();
    }

    // The angle that gives the smallest bounding box.
    float bestArea = INFINITY, angle = 0, left = 0, right = 0, top = 0, bottom = 0;
    for (int degrees = 0; degrees < 90; degrees += 3) {
        const float a = degrees * float(M_PI) / 180, c = std::cos(a), s = std::sin(a);
        float x0 = INFINITY, x1 = -INFINITY, z0 = INFINITY, z1 = -INFINITY;
        for (int i : region) {
            const float wx = (grid.samples[i].x + 0.5f) * kCell, wz = (grid.samples[i].z + 0.5f) * kCell;
            const float x = wx * c - wz * s, z = wx * s + wz * c;
            x0 = std::min(x0, x); x1 = std::max(x1, x);
            z0 = std::min(z0, z); z1 = std::max(z1, z);
        }
        const float area = (x1 - x0 + kCell) * (z1 - z0 + kCell);
        if (area < bestArea) { bestArea = area; angle = a; left = x0; right = x1; top = z0; bottom = z1; }
    }

    // Resample along those axes, with an empty border so that filling gaps can't reach the edge.
    const float c = std::cos(angle), s = std::sin(angle);
    const int columns = int(std::ceil((right - left) / kCell)) + 3, rows = int(std::ceil((bottom - top) / kCell)) + 3;
    const float centreX = (left + right) / 2, centreZ = (top + bottom) / 2;
    std::vector<bool> cells(size_t(columns) * rows);
    for (int r = 0; r < rows; ++r)
        for (int col = 0; col < columns; ++col) {
            const float x = centreX + (col + 0.5f - columns * 0.5f) * kCell, z = centreZ + (r + 0.5f - rows * 0.5f) * kCell;
            const int gx = int(std::floor((x * c + z * s) / kCell)), gz = int(std::floor((z * c - x * s) / kCell));
            cells[size_t(r) * columns + col] = gx >= 0 && gz >= 0 && gx < grid.columns && gz < grid.rows && inside[size_t(gz) * grid.columns + gx];
        }

    // Fill gaps up to two cells wide: grow by one cell, then shrink by one.
    auto spread = [&](bool value) {
        const std::vector<bool> before = cells;
        for (int r = 0; r < rows; ++r)
            for (int col = 0; col < columns; ++col)
                for (int dr = -1; dr <= 1; ++dr)
                    for (int dc = -1; dc <= 1; ++dc) {
                        const int nr = r + dr, nc = col + dc;
                        if (nr >= 0 && nc >= 0 && nr < rows && nc < columns && before[size_t(nr) * columns + nc] == value)
                            cells[size_t(r) * columns + col] = value;
                    }
    };
    spread(true);
    spread(false);

    // Largest filled square ending at each cell.
    std::vector<int> square(cells.size());
    int largest = 0;
    for (int r = 1; r < rows; ++r)
        for (int col = 1; col < columns; ++col) {
            const size_t i = size_t(r) * columns + col;
            if (cells[i]) square[i] = 1 + std::min({square[i - 1], square[i - columns], square[i - columns - 1]});
            largest = std::max(largest, square[i]);
        }
    if (largest < kMinCells) return false;

    XrPosef pose{};
    pose.orientation = {0, std::sin(angle / 2), 0, std::cos(angle / 2)};
    pose.position = {grid.left + centreX * c + centreZ * s, height, grid.top + centreZ * c - centreX * s};
    surfaces.emplace_back(pose, -columns * kCell / 2, -rows * kCell / 2, columns, rows, std::move(cells));
    return true;
}
}

std::vector<Surface> findSurfaces(const std::vector<Submesh>& mesh) {
    std::vector<Surface> surfaces;
    const std::vector<Triangle> triangles = upwardTriangles(mesh);
    SampleGrid grid(triangles);
    if (grid.samples.empty()) return surfaces;

    const auto [low, high] = std::minmax_element(grid.samples.begin(), grid.samples.end(), [](auto& a, auto& b) { return a.height < b.height; });
    const float base = low->height;
    auto bin = [&](float height) { return int((height - base) / kBin); };
    std::vector<int> histogram(bin(high->height) + kWindow + 1);
    for (const auto& s : grid.samples) ++histogram[bin(s.height)];

    // Take the most common height, then every connected area near it, and repeat with what's left.
    std::vector<int> region;
    for (;;) {
        int start = 0, most = 0;
        for (int i = 0; i + kWindow <= int(histogram.size()); ++i) {
            int count = 0;
            for (int j = 0; j < kWindow; ++j) count += histogram[i + j];
            if (count > most) { most = count; start = i; }
        }
        if (most < kMinCells * kMinCells) break;

        auto near = [&](const Sample& s) { return !s.used && bin(s.height) >= start && bin(s.height) < start + kWindow; };
        for (int first = 0; first < int(grid.samples.size()); ++first) {
            if (!near(grid.samples[first])) continue;
            region.assign(1, first);
            grid.samples[first].used = true;
            for (size_t next = 0; next < region.size(); ++next) {
                const Sample from = grid.samples[region[next]];
                --histogram[bin(from.height)];
                for (const auto& [dx, dz] : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}})
                    grid.forCell(from.x + dx, from.z + dz, [&](int i) {
                        Sample& to = grid.samples[i];
                        if (!near(to) || std::abs(to.height - from.height) > kMaxStep) return;
                        to.used = true;
                        region.push_back(i);
                    });
            }
            if (region.size() >= kMinCells * kMinCells) makeSurface(grid, region, surfaces);
        }
    }
    auto sort = [&] { std::sort(surfaces.begin(), surfaces.end(), [](const Surface& a, const Surface& b) { return a.area() > b.area(); }); };
    sort();
    joinTables(surfaces, triangles, base);
    sort();
    return surfaces;
}

void keepUnchanged(std::vector<Surface>& surfaces, const std::vector<Surface>& old) {
    for (Surface& s : surfaces)
        for (const Surface& o : old) {
            if (s.isWhole() != o.isWhole()) continue;
            const XrVector3f offset = s.pose().position - o.pose().position;
            if (s.isWhole()) {
                // This has to fit well, so it only ignores what noise does.
                const Surface::Rectangle a = s.bounds(), b = o.bounds();
                const float turn = 2 * std::acos(std::min(1.0f, std::abs(s.pose().orientation.y * o.pose().orientation.y + s.pose().orientation.w * o.pose().orientation.w)));
                if (std::abs(offset.y) > 0.01f || std::hypot(offset.x, offset.z) > kSteady || std::abs(a.width - b.width) > kSteady ||
                    std::abs(a.depth - b.depth) > kSteady || turn * std::max(a.width, a.depth) / 2 > kSteady) continue;
                s = o;
                break;
            }
            if (std::abs(offset.y) < 0.01f && std::hypot(offset.x, offset.z) < 0.04f && std::abs(s.area() - o.area()) < 0.1f * o.area()) {
                s = o;
                break;
            }
        }
}
