#include "RoomMesh.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <system_error>

namespace {
constexpr uint32_t kMagic = 0x314d5258;       // "XRM1"
constexpr uint32_t kMostBlocks = 100'000, kMostValues = 50'000'000;  // more than any room has

struct Close { void operator()(FILE* file) const { fclose(file); } };
using File = std::unique_ptr<FILE, Close>;

template <class T> bool write(FILE* file, const T* values, size_t count) { return fwrite(values, sizeof(T), count, file) == count; }
template <class T> bool read(FILE* file, T* values, size_t count) { return fread(values, sizeof(T), count, file) == count; }
}

bool saveRoom(const std::string& path, const std::vector<Submesh>& room) {
    const std::string unfinished = path + ".part";
    File file(fopen(unfinished.c_str(), "wb"));
    if (!file) return false;
    const uint32_t header[] = {kMagic, uint32_t(room.size())};
    bool good = write(file.get(), header, 2);
    for (const Submesh& m : room) {
        const uint32_t counts[] = {uint32_t(m.positions.size()), uint32_t(m.indices.size())};
        good = good && write(file.get(), &m.pose, 1) && write(file.get(), counts, 2) &&
               write(file.get(), m.positions.data(), m.positions.size()) && write(file.get(), m.indices.data(), m.indices.size());
    }
    good = fclose(file.release()) == 0 && good;
    std::error_code error;
    if (good) std::filesystem::rename(unfinished, path, error);
    return good && !error;
}

bool loadRoom(const std::string& path, std::vector<Submesh>& room) {
    File file(fopen(path.c_str(), "rb"));
    uint32_t header[2];
    if (!file || !read(file.get(), header, 2) || header[0] != kMagic || header[1] > kMostBlocks) return false;
    room.assign(header[1], {});
    for (Submesh& m : room) {
        uint32_t counts[2];
        if (!read(file.get(), &m.pose, 1) || !read(file.get(), counts, 2) || counts[0] > kMostValues || counts[1] > kMostValues) return false;
        m.positions.resize(counts[0]);
        m.indices.resize(counts[1]);
        if (!read(file.get(), m.positions.data(), m.positions.size()) || !read(file.get(), m.indices.data(), m.indices.size())) return false;
        if (std::any_of(m.indices.begin(), m.indices.end(), [&](uint32_t i) { return i >= m.positions.size(); })) return false;
        if (std::any_of(m.positions.begin(), m.positions.end(), [](XrVector3f p) { return !std::isfinite(p.x + p.y + p.z); })) return false;
    }
    return true;
}
