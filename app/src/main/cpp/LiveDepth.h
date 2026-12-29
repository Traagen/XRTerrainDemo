#pragma once
#include "DepthSensor.h"
#include "VulkanContext.h"
#include "XrMath.h"
#include <deque>
#include <future>
#include <memory>
#include <utility>

// Corrects the room mesh with live depth. The mesh is steady but takes seconds to notice a change.
// Depth is quick but noisy. So the mesh decides what hides the terrain, except where the two
// clearly disagree. While something moves, and until the mesh has had time to catch up, small
// disagreements count too, at the price of some flicker. The comparison runs in the background, and shaders/depth.glsl reads the result.
class LiveDepth {
public:
    using Triangles = std::shared_ptr<const std::vector<XrVector3f>>;  // three corners each

    // The terrain's base. The mesh leaves out the surface that it stands on.
    struct Base {
        Mat4 worldToTerrain;
        float width, depth;
        static constexpr float kAbove = 0.12f, kBelow = 0.1f, kMargin = 0.1f;  // how far out it is left out
        bool contains(XrVector3f world, float margin) const {
            const XrVector3f p = transformPoint(worldToTerrain, world);  // z up, origin at a corner
            return p.x > -margin && p.x < width + margin && p.y > -margin && p.y < depth + margin && p.z > -kBelow && p.z < kAbove;
        }
        // Whether the line from an eye through a point meets the terrain's base behind the point.
        bool isBehind(XrVector3f eye, XrVector3f world) const {
            const XrVector3f from = transformPoint(worldToTerrain, eye), through = transformPoint(worldToTerrain, world);
            if (from.z <= through.z || through.z <= 0) return false;
            const XrVector3f p = from + (through - from) * (from.z / (from.z - through.z));
            return p.x > -kMargin && p.x < width + kMargin && p.y > -kMargin && p.y < depth + kMargin;
        }
    };

    explicit LiveDepth(const VulkanContext& vk);
    ~LiveDepth();
    LiveDepth(const LiveDepth&) = delete;
    LiveDepth& operator=(const LiveDepth&) = delete;

    // Starts comparing an image with the mesh. The image is ignored inside the balls, which leaves
    // the mesh to decide there.
    void add(const DepthSensor::Image& image, std::vector<DepthSensor::Ball> ignore, Triangles mesh, const Base& base);
    // Prepares the finished images for this frame. Without recent ones only the mesh counts. The time is from any steady clock, in seconds.
    void update(uint32_t frame, double time, const Base& base);
    void clear();

    VkDescriptorSetLayout setLayout() const { return m_setLayout; }
    VkDescriptorSet set(uint32_t frame) const { return m_sets[frame]; }

    struct Stats {
        std::vector<float> times;     // milliseconds to compare each image
        float added = 0, gone = 0;    // the sum over images of the share where the mesh lacks or still has something
        uint32_t skipped = 0;         // images that came while another was being compared
        uint32_t movement = 0;        // the most pixels that something moved into
        uint32_t quick = 0;           // images compared while something moved or shortly after
    };
    Stats takeStats() { return std::exchange(m_stats, {}); }

private:
    static constexpr uint32_t kImages = 6;                         // as in depth.glsl
    static constexpr uint32_t kSlots = kImages + kFramesInFlight;  // the GPU may still be reading older ones
    // What the left view saw, without the ignored parts. It has fewer gaps than the right one.
    struct Seen {
        XrPosef pose;
        XrFovf fov;
        std::vector<float> depths;
    };
    struct Compared {
        DepthSensor::Image image;   // without its depths
        std::vector<float> maps;    // as in depth.glsl: new left and right, nearest left and right
        double added = 0;
        uint32_t slot = 0;
        float time = 0, addedShare = 0, goneShare = 0;
        std::shared_ptr<const Seen> seen;
        uint32_t movement = 0;
        bool quick = false;
    };
    static Compared compare(const DepthSensor::Image& image, const std::vector<float>& depths,
                            const std::vector<DepthSensor::Ball>& ignore, const Triangles& mesh, const Base& base,
                            const Seen* earlier, bool quick);

    const VulkanContext& m_vk;
    std::future<Compared> m_work;
    std::deque<Compared> m_images;  // newest first
    std::deque<std::shared_ptr<const Seen>> m_seen;  // newest first
    XrTime m_quickUntil = 0;
    uint32_t m_nextSlot = 0;
    Stats m_stats;
    std::array<Buffer, kFramesInFlight> m_headers;
    Buffer m_depths;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kFramesInFlight> m_sets{};
};
