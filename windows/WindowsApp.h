#pragma once
#include <windows.h>
#include "GrowingTerrain.h"
#include "History.h"
#include "Hud.h"
#include "OverlayRenderer.h"
#include "TerrainRenderer.h"
#include "VulkanContext.h"
#include <array>
#include <memory>
#include <utility>
#include <vector>

// Shows a terrain of a chosen size in a window, controlled with the mouse and keyboard.
// It uses the headset app's generator, renderers and panel, but nothing of the real room.
class WindowsApp {
public:
    explicit WindowsApp(HINSTANCE instance);
    ~WindowsApp();
    WindowsApp(const WindowsApp&) = delete;
    WindowsApp& operator=(const WindowsApp&) = delete;

    void run();

private:
    struct Frame {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        VkSemaphore acquired = VK_NULL_HANDLE;
    };
    struct Target {
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
        VkSemaphore rendered = VK_NULL_HANDLE;
    };
    enum class Drag { None, Panel, Orbit, Pan };

    static LRESULT CALLBACK onMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void onKey(WPARAM key, bool repeated);
    void createWindow(HINSTANCE instance);
    void createSwapchain();
    void destroySwapchain();
    void createNoDepth();
    void newTerrain(unsigned seed, bool finishNoise = false);
    void resetView();
    void togglePage(Hud::Page page);
    void act(Hud::Action action);
    void remember() { m_history.record({m_settings, m_terrain->seed(), m_width, m_depth}); }
    void updateHud(double time);
    void buildOverlay();
    void renderFrame();

    XrPosef cameraPose() const;
    std::pair<XrVector3f, XrVector3f> mouseRay() const;  // where it starts, and its direction
    XrFovf cameraFov() const;
    float viewDistance() const;

    HWND m_window = nullptr;
    bool m_quit = false, m_resized = false, m_rendering = false;

    std::unique_ptr<VulkanContext> m_vk;
    VkSurfaceKHR m_surface = VK_NULL_HANDLE;
    VkSwapchainKHR m_swapchain = VK_NULL_HANDLE;
    VkSurfaceFormatKHR m_format{};
    VkExtent2D m_extent{};
    std::vector<Target> m_targets;
    Image m_msaaColor, m_msaaDepth;
    VkRenderPass m_renderPass = VK_NULL_HANDLE;
    std::array<Frame, kFramesInFlight> m_frames;
    uint32_t m_frameIndex = 0;

    // Stands in for LiveDepth, whose data the terrain's shader reads. All zeros mean no images.
    std::array<Buffer, 2> m_noDepth;
    VkDescriptorSetLayout m_noDepthLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_noDepthPool = VK_NULL_HANDLE;
    VkDescriptorSet m_noDepthSet = VK_NULL_HANDLE;

    std::unique_ptr<FrameStats> m_stats;
    std::unique_ptr<TerrainRenderer> m_terrainRenderer;
    std::unique_ptr<OverlayRenderer> m_overlay;
    std::unique_ptr<GrowingTerrain> m_terrain;
    GeneratorSettings m_settings;
    History m_history;
    float m_width = 1.2f, m_depth = 0.8f;

    Hud m_hud;
    bool m_hudInRoom = false;  // stands beside the terrain, as on the headset
    POINT m_mouse{};
    bool m_mouseInside = false;
    Drag m_drag = Drag::None;

    // The camera circles around a point.
    XrVector3f m_centre{};
    float m_yaw = 0, m_pitch = 0, m_zoom = 1;
};
