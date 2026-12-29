#include "FrameStats.h"
#include <vector>

namespace {
constexpr double kPeriod = 0.5, kPause = 0.5;  // seconds to average over, and between frames that don't belong together
}

FrameStats::FrameStats(const VulkanContext& vk) : m_vk(vk) {
    uint32_t count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vk.physicalDevice, &count, nullptr);
    std::vector<VkQueueFamilyProperties> families(count);
    vkGetPhysicalDeviceQueueFamilyProperties(vk.physicalDevice, &count, families.data());
    const uint32_t bits = families[vk.queueFamily].timestampValidBits;
    if (!bits) return;
    m_validBits = bits < 64 ? (uint64_t(1) << bits) - 1 : ~uint64_t(0);
    VkPhysicalDeviceProperties properties;
    vkGetPhysicalDeviceProperties(vk.physicalDevice, &properties);
    m_tick = properties.limits.timestampPeriod * 1e-6f;
    VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = 2 * kFramesInFlight;
    VK_CHECK(vkCreateQueryPool(vk.device, &info, nullptr, &m_times));
}

FrameStats::~FrameStats() { vkDestroyQueryPool(m_vk.device, m_times, nullptr); }

void FrameStats::begin(VkCommandBuffer cmd, uint32_t frame, double time) {
    if (m_times) {
        uint64_t times[2];
        if (m_timed[frame] && vkGetQueryPoolResults(m_vk.device, m_times, 2 * frame, 2, sizeof(times), times, sizeof(times[0]), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
            m_gpuTime += float((times[1] - times[0]) & m_validBits) * m_tick;
            ++m_gpuFrames;
        }
        vkCmdResetQueryPool(cmd, m_times, 2 * frame, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, m_times, 2 * frame);
        m_timed[frame] = true;
    }

    const bool paused = time - m_last > kPause;
    m_last = time;
    if (!paused) {
        ++m_frames;
        if (time - m_start < kPeriod) return;
        m_average = {float(m_frames / (time - m_start)), m_gpuFrames ? std::optional(m_gpuTime / float(m_gpuFrames)) : std::nullopt, m_triangles};
    }
    m_start = time;
    m_frames = m_gpuFrames = 0;
    m_gpuTime = 0;
}

void FrameStats::end(VkCommandBuffer cmd, uint32_t frame, uint32_t triangles) {
    if (m_times) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_times, 2 * frame + 1);
    m_triangles = triangles;
}
