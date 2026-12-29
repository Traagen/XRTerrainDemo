#pragma once
#include "VulkanContext.h"
#include <array>
#include <cstdint>
#include <optional>

// Measures how fast and how much is drawn, averaged over half a second so that it can be read.
class FrameStats {
public:
    struct Average {
        float rate = 0;            // frames per second
        std::optional<float> gpu;  // milliseconds that the GPU works on each frame, if it can tell
        uint32_t triangles = 0;    // in each frame, for one eye
    };

    explicit FrameStats(const VulkanContext& vk);
    ~FrameStats();
    FrameStats(const FrameStats&) = delete;
    FrameStats& operator=(const FrameStats&) = delete;

    // Call these before and after everything else in a frame's commands, outside a render pass. The GPU has to be
    // done with the commands that this frame had before. The time is from any steady clock, in seconds.
    void begin(VkCommandBuffer cmd, uint32_t frame, double time);
    void end(VkCommandBuffer cmd, uint32_t frame, uint32_t triangles);

    // Nothing until enough has been drawn.
    const std::optional<Average>& average() const { return m_average; }

private:
    const VulkanContext& m_vk;
    VkQueryPool m_times = VK_NULL_HANDLE;  // the start and end of each frame; null if the GPU has no clock
    uint64_t m_validBits = 0;
    float m_tick = 0;                      // milliseconds
    std::array<bool, kFramesInFlight> m_timed{};

    double m_start = 0, m_last = 0;  // of the frames below
    uint32_t m_frames = 0, m_gpuFrames = 0, m_triangles = 0;
    float m_gpuTime = 0;
    std::optional<Average> m_average;
};
