#include "LiveDepth.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <limits>

namespace {
constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr uint32_t kMaxResolution = 320;
constexpr size_t kSlotFloats = 4 * kMaxResolution * kMaxResolution;
constexpr double kFade = 0.1;      // seconds for a new image to take effect, about the time between them
constexpr double kLifetime = 1.0;
constexpr float kInFront = 0.2f;   // metres in front of an ignored ball from which things count again

// How far depth and mesh have to be apart to disagree, in metres at up to a metre away and
// proportionally more beyond. Matches occluder.vert.
constexpr float kTolerance = 0.07f;
// The two also have to disagree about everything this many pixels around, because depth is
// noisy at edges. Eight are about 4 cm at 60 cm.
constexpr int kReach = 8;
constexpr int kQuickReach = 5;  // while something moves
// One depth camera can't see a strip to the right of close objects in the right view, and the
// runtime makes up distances there.
constexpr int kStrip = 16;
// Something new has to fill a square that reaches this far from its middle, or it is noise.
constexpr int kCore = 2;

// Movement is a change from this many images ago, about half a second, that covers this many pixels.
constexpr size_t kMovementImages = 5;
constexpr uint32_t kMovementPixels = 40;
constexpr XrDuration kCatchUp = 5'000'000'000;  // nanoseconds for the mesh to notice a movement, which took up to 4 s

float tolerance(float distance) { return kTolerance * std::max(distance, 1.0f); }

// Matches the buffer in depth.glsl.
struct Header {
    struct View { Mat4 toCamera, fromCamera; float tangents[4]; } views[12];
    Mat4 worldToTerrain;
    float weights[6];
    int32_t slots[6];
    float width, depth;
    int32_t resolution, padding;
};
static_assert(sizeof(Header) == 12 * 144 + 128);

// Between a depth camera's space and the pixels of its image, with centres at whole numbers.
struct Camera {
    Mat4 toCamera;
    float left, top, stepX, stepY;

    Camera(const XrPosef& pose, const XrFovf& fov, int size)
        : toCamera(rigidInverse(fromPose(pose))), left(std::tan(fov.angleLeft)), top(std::tan(fov.angleUp)),
          stepX((std::tan(fov.angleRight) - left) / size), stepY((std::tan(fov.angleDown) - top) / size) {}
    // The pixel, and the distance along the view direction as z. Meaningless if that isn't positive.
    XrVector3f project(XrVector3f p) const {
        const XrVector3f c = transformPoint(toCamera, p);
        const float distance = -c.z;
        return {(c.x / distance - left) / stepX - 0.5f, (c.y / distance - top) / stepY - 0.5f, distance};
    }
    // The point that a pixel shows, in the camera's space.
    XrVector3f unproject(int x, int y, float distance) const {
        return {(left + (x + 0.5f) * stepX) * distance, (top + (y + 0.5f) * stepY) * distance, -distance};
    }
};

// Makes the depths around a ball unknown. It takes a whole disc, apart from things well in front.
void ignoreBall(float* depths, int size, const Camera& camera, const DepthSensor::Ball& ball) {
    const XrVector3f c = camera.project(ball.centre);
    if (c.z < 0.05f) return;
    const float radius = ball.radius / c.z / camera.stepX;
    const int y0 = std::max(0, int(std::ceil(c.y - radius))), y1 = std::min(size - 1, int(std::floor(c.y + radius)));
    for (int y = y0; y <= y1; ++y) {
        const float half = std::sqrt(std::max(0.0f, radius * radius - (y - c.y) * (y - c.y)));
        const int x0 = std::max(0, int(std::ceil(c.x - half))), x1 = std::min(size - 1, int(std::floor(c.x + half)));
        for (int x = x0; x <= x1; ++x)
            if (depths[y * size + x] > c.z - kInFront) depths[y * size + x] = 0;
    }
}

// Draws the distance to the nearest triangle, or infinity where there is none.
void drawDistances(const std::vector<XrVector3f>& triangles, const Camera& camera, int size, float* out) {
    std::fill_n(out, size * size, kInfinity);
    for (size_t i = 0; i + 2 < triangles.size(); i += 3) {
        const XrVector3f a = camera.project(triangles[i]), b = camera.project(triangles[i + 1]), c = camera.project(triangles[i + 2]);
        if (a.z < 0.05f || b.z < 0.05f || c.z < 0.05f) continue;
        const float minX = std::min({a.x, b.x, c.x}), maxX = std::max({a.x, b.x, c.x});
        const float minY = std::min({a.y, b.y, c.y}), maxY = std::max({a.y, b.y, c.y});
        if (maxX < 0 || maxY < 0 || minX > size - 1 || minY > size - 1) continue;
        const float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (std::abs(area) < 1e-6f) continue;
        const int x0 = std::max(0, int(std::ceil(minX))), x1 = std::min(size - 1, int(std::floor(maxX)));
        const int y0 = std::max(0, int(std::ceil(minY))), y1 = std::min(size - 1, int(std::floor(maxY)));
        const float ia = 1 / a.z, ib = 1 / b.z, ic = 1 / c.z;  // these change linearly across the image
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) {
                const float wb = ((x - a.x) * (c.y - a.y) - (y - a.y) * (c.x - a.x)) / area;
                const float wc = ((b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x)) / area;
                const float wa = 1 - wb - wc;
                if (wa < -1e-4f || wb < -1e-4f || wc < -1e-4f) continue;
                float& d = out[y * size + x];
                d = std::min(d, 1 / (wa * ia + wb * ib + wc * ic));
            }
    }
}

// The smallest value within a rectangle that reaches this far from each pixel.
void spreadNearest(const float* in, float* out, int size, int left, int right, int vertical) {
    std::vector<float> rows(in, in + size * size);
    for (int y = 0; y < size; ++y)
        for (int offset = -left; offset <= right; ++offset) {
            const float* from = in + y * size + offset;
            float* to = rows.data() + y * size;
            for (int x = std::max(0, -offset); x < std::min(size, size - offset); ++x) to[x] = std::min(to[x], from[x]);
        }
    std::copy(rows.begin(), rows.end(), out);
    for (int y = 0; y < size; ++y)
        for (int from = std::max(0, y - vertical); from <= std::min(size - 1, y + vertical); ++from)
            for (int x = 0; x < size; ++x) out[y * size + x] = std::min(out[y * size + x], rows[from * size + x]);
}

// How many pixels show something where an earlier image saw through to things behind it. What only
// comes into view because the head moved was behind something before, so it doesn't count.
// Only counts what is between the viewer and the terrain, and what the mesh doesn't have yet.
uint32_t countMovement(const float* now, const float* room, const Camera& camera, const Mat4& toWorld, const LiveDepth::Base& base,
                       const float* before, const Camera& earlier, int size) {
    const int count = size * size;
    const XrVector3f eye = transformPoint(toWorld, {0, 0, 0});
    std::vector<float> nearest(count), moved(count, 0.0f), solid(count);  // moved and solid are 0 where false, or else -1
    spreadNearest(before, nearest.data(), size, kCore, kCore, kCore);
    for (int i = 0; i < count; ++i) {
        const float d = now[i];
        if (d <= 0 || std::isinf(d) || d >= room[i] - tolerance(d)) continue;
        const XrVector3f world = transformPoint(toWorld, camera.unproject(i % size, i / size, d));
        if (base.contains(world, LiveDepth::Base::kMargin) || !base.isBehind(eye, world)) continue;
        const XrVector3f p = earlier.project(world);
        if (p.z < 0.05f) continue;
        const int x = int(std::lround(p.x)), y = int(std::lround(p.y));
        if (x < 0 || y < 0 || x >= size || y >= size) continue;
        if (p.z < nearest[y * size + x] - tolerance(p.z)) moved[i] = -1;
    }
    // Leave out specks, as for new things.
    for (float& m : moved) m = -1 - m;  // now 0 where true, or else -1
    spreadNearest(moved.data(), solid.data(), size, kCore, kCore, kCore);
    return uint32_t(std::count(solid.begin(), solid.end(), 0.0f));
}
}

LiveDepth::LiveDepth(const VulkanContext& vk) : m_vk(vk) {
    for (auto& b : m_headers) {
        b = vk.createMappedBuffer(sizeof(Header), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        memset(b.mapped, 0, sizeof(Header));
    }
    m_depths = vk.createMappedBuffer(kSlots * kSlotFloats * sizeof(float), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);

    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = std::size(bindings);
    layout.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(vk.device, &layout, nullptr, &m_setLayout));
    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * kFramesInFlight};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = kFramesInFlight;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &poolSize;
    VK_CHECK(vkCreateDescriptorPool(vk.device, &pool, nullptr, &m_pool));
    std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
    layouts.fill(m_setLayout);
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = m_pool;
    alloc.descriptorSetCount = kFramesInFlight;
    alloc.pSetLayouts = layouts.data();
    VK_CHECK(vkAllocateDescriptorSets(vk.device, &alloc, m_sets.data()));
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        const VkDescriptorBufferInfo buffers[] = {{m_headers[i].handle, 0, VK_WHOLE_SIZE}, {m_depths.handle, 0, VK_WHOLE_SIZE}};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = m_sets[i];
        write.descriptorCount = 2;  // continues into binding 1
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = buffers;
        vkUpdateDescriptorSets(vk.device, 1, &write, 0, nullptr);
    }
}

LiveDepth::~LiveDepth() {
    if (m_work.valid()) m_work.wait();
    vkDestroyDescriptorPool(m_vk.device, m_pool, nullptr);
    vkDestroyDescriptorSetLayout(m_vk.device, m_setLayout, nullptr);
    for (auto& b : m_headers) m_vk.destroy(b);
    m_vk.destroy(m_depths);
}

void LiveDepth::clear() {
    if (m_work.valid()) m_work.get();
    m_images.clear();
    m_seen.clear();
    m_quickUntil = 0;
}

void LiveDepth::add(const DepthSensor::Image& image, std::vector<DepthSensor::Ball> ignore, Triangles mesh, const Base& base) {
    if (!image.depths || !mesh || image.resolution > kMaxResolution) return;
    if (m_work.valid()) {
        ++m_stats.skipped;
        return;
    }
    // The image's own depths are only valid until the next one is acquired.
    std::vector<float> depths(image.depths, image.depths + 2 * image.resolution * image.resolution);
    m_work = std::async(std::launch::async, [image, depths = std::move(depths), ignore = std::move(ignore), mesh = std::move(mesh), base,
                                               earlier = m_seen.empty() ? nullptr : m_seen.back(), quick = image.captured < m_quickUntil] {
        return compare(image, depths, ignore, mesh, base, earlier.get(), quick);
    });
}

LiveDepth::Compared LiveDepth::compare(const DepthSensor::Image& image, const std::vector<float>& depths,
                                       const std::vector<DepthSensor::Ball>& ignore, const Triangles& mesh, const Base& base,
                                       const Seen* earlier, bool quick) {
    const auto start = std::chrono::steady_clock::now();
    const int size = int(image.resolution), count = size * size;
    Compared result;
    result.image = image;
    result.image.depths = nullptr;
    result.maps.resize(4 * count);
    std::vector<float> room(count), expected(count), certain(count), beside(count);  // certain and beside are 0 where true
    uint32_t added = 0, gone = 0;
    for (int eye = 0; eye < 2; ++eye) {
        const Camera camera(image.poses[eye], image.fovs[eye], size);
        float* seen = result.maps.data() + eye * count;
        float* nearest = result.maps.data() + (2 + eye) * count;
        std::copy_n(depths.data() + eye * count, count, seen);
        for (const auto& ball : ignore) ignoreBall(seen, size, camera, ball);
        drawDistances(*mesh, camera, size, room.data());
        if (eye == 0) {
            if (earlier && earlier->depths.size() == size_t(count))
                result.movement = countMovement(seen, room.data(), camera, fromPose(image.poses[eye]), base, earlier->depths.data(),
                                                Camera(earlier->pose, earlier->fov, size), size);
            quick |= result.movement >= kMovementPixels;
            result.quick = quick;
            result.seen = std::make_shared<const Seen>(Seen{image.poses[eye], image.fovs[eye], std::vector<float>(seen, seen + count)});
        }
        // Unknown depths are 0, so everything near one becomes unknown here.
        const int reach = quick ? kQuickReach : kReach;
        spreadNearest(seen, nearest, size, reach, reach, reach);

        // Take away what depth sees past, so that it can't pass for something new behind it.
        for (int i = 0; i < count; ++i)
            if (nearest[i] > room[i] + tolerance(room[i])) {
                room[i] = kInfinity;
                ++gone;
            }
        if (quick) {
            for (int i = 0; i < count; ++i) {
                if (seen[i] <= 0) continue;
                if (seen[i] < room[i] - tolerance(seen[i])) ++added;
                else seen[i] = kInfinity;
            }
            continue;
        }
        const int strip = eye == 0 ? kReach : kStrip;
        spreadNearest(room.data(), expected.data(), size, strip, kReach, kReach);
        // Something new is certain only away from the edges of the mesh. If a known object moves,
        // that leaves a gap between the two, so also accept what is new beside something certain.
        // The surface under the terrain isn't in the mesh, but it isn't new either.
        const Mat4 toWorld = fromPose(image.poses[eye]);
        for (int i = 0; i < count; ++i) {
            certain[i] = 1;
            const float d = seen[i];
            if (d <= 0 || d >= expected[i] - tolerance(d)) continue;
            if (std::isinf(d) || !base.contains(transformPoint(toWorld, camera.unproject(i % size, i / size, d)), Base::kMargin)) certain[i] = 0;
        }
        // Shrink the certain areas so that specks disappear, then grow them again and beyond.
        for (float& c : certain) c = -c;
        spreadNearest(certain.data(), beside.data(), size, kCore, kCore, kCore);
        for (int i = 0; i < count; ++i) certain[i] = -beside[i];
        const int grow = kCore + 1;
        spreadNearest(certain.data(), beside.data(), size, grow + kReach, grow + strip, grow + kReach);
        for (int i = 0; i < count; ++i) {
            if (seen[i] <= 0) continue;
            if (beside[i] == 0 && seen[i] < room[i] - tolerance(seen[i])) ++added;
            else seen[i] = kInfinity;
        }
    }
    result.addedShare = float(added) / (2 * count);
    result.goneShare = float(gone) / (2 * count);
    result.time = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
    return result;
}

void LiveDepth::update(uint32_t frame, double time, const Base& base) {
    if (m_work.valid() && m_work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        Compared done = m_work.get();
        if (!m_images.empty() && m_images.front().image.resolution != done.image.resolution) m_images.clear();
        done.added = time;
        done.slot = m_nextSlot;
        m_nextSlot = (m_nextSlot + 1) % kSlots;
        memcpy(static_cast<float*>(m_depths.mapped) + done.slot * done.maps.size(), done.maps.data(), done.maps.size() * sizeof(float));
        done.maps = {};
        m_stats.times.push_back(done.time);
        m_stats.added += done.addedShare;
        m_stats.gone += done.goneShare;
        m_stats.movement = std::max(m_stats.movement, done.movement);
        m_stats.quick += done.quick;
        if (done.movement >= kMovementPixels) {
            if (done.image.captured >= m_quickUntil) LOGI("Something moved, %u pixels", done.movement);
            m_quickUntil = done.image.captured + kCatchUp;
        }
        m_seen.push_front(std::move(done.seen));
        if (m_seen.size() > kMovementImages) m_seen.pop_back();
        m_images.push_front(std::move(done));
        if (m_images.size() > kImages) m_images.pop_back();
    }
    while (!m_images.empty() && time - m_images.back().added > kLifetime) m_images.pop_back();

    Header header{};
    // The newest image fades in while the oldest fades out, so that nothing jumps.
    const float fade = m_images.empty() ? 0 : float(std::min(1.0, (time - m_images.front().added) / kFade));
    for (size_t i = 0; i < m_images.size(); ++i) {
        const Compared& c = m_images[i];
        header.weights[i] = m_images.size() == 1 ? 1 : i == 0 ? fade : i == kImages - 1 ? 1 - fade : 1;
        header.slots[i] = int32_t(c.slot);
        header.resolution = int32_t(c.image.resolution);
        for (int eye = 0; eye < 2; ++eye) {
            Header::View& view = header.views[2 * i + eye];
            view.fromCamera = base.worldToTerrain * fromPose(c.image.poses[eye]);
            view.toCamera = rigidInverse(view.fromCamera);
            const XrFovf& fov = c.image.fovs[eye];
            const float angles[] = {fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown};
            for (int k = 0; k < 4; ++k) view.tangents[k] = std::tan(angles[k]);
        }
    }
    header.worldToTerrain = base.worldToTerrain;
    header.width = base.width;
    header.depth = base.depth;
    memcpy(m_headers[frame].mapped, &header, sizeof(header));
}
