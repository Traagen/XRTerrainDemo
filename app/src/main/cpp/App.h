#pragma once
#include "Common.h"
#include "Terrain.h"
#include "TerrainRenderer.h"
#include "VulkanContext.h"
#include <android_native_app_glue.h>
#include <array>
#include <memory>
#include <vector>

// Owns the OpenXR session and runs the frame loop.
class App {
public:
    explicit App(android_app* app);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    void run();

private:
    struct Frame {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
    };

    void createInstance();
    void createSession();
    void createSwapchain();
    void createRenderPass();
    void createFramebuffers();
    void pollXrEvents();
    void onSessionState(XrSessionState state);
    void renderFrame();
    bool renderViews(XrTime displayTime, std::array<XrCompositionLayerProjectionView, 2>& layerViews);
    void logFrameRate();

    android_app* m_app;
    XrInstance m_instance = XR_NULL_HANDLE;
    XrSystemId m_system = XR_NULL_SYSTEM_ID;
    XrSession m_session = XR_NULL_HANDLE;
    XrSpace m_space = XR_NULL_HANDLE;
    XrEnvironmentBlendMode m_blendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    bool m_running = false;
    bool m_finished = false;

    std::unique_ptr<VulkanContext> m_vk;
    XrSwapchain m_swapchain = XR_NULL_HANDLE;
    VkFormat m_colorFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D m_extent{};
    std::vector<VkImageView> m_swapchainViews;
    std::vector<VkFramebuffer> m_framebuffers;
    Image m_msaaColor, m_msaaDepth;
    VkRenderPass m_renderPass = VK_NULL_HANDLE;
    std::array<Frame, kFramesInFlight> m_frames;
    uint32_t m_frameIndex = 0;

    std::unique_ptr<Terrain> m_terrain;
    std::unique_ptr<TerrainRenderer> m_renderer;
    bool m_growing = true;
    uint32_t m_framesSinceLog = 0;
    double m_lastLogTime = 0;
};
