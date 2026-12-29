#pragma once
#include "Common.h"
#include "DepthSensor.h"
#include "HandOccluder.h"
#include "History.h"
#include "Hud.h"
#include "LiveDepth.h"
#include "OverlayRenderer.h"
#include "SceneMesh.h"
#include "SceneMeshRenderer.h"
#include "SurfaceFinder.h"
#include "Terrain.h"
#include "TerrainRenderer.h"
#include "VulkanContext.h"
#include <android_native_app_glue.h>
#include <array>
#include <future>
#include <memory>
#include <optional>
#include <string>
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
    // What one reading of the room produced.
    struct Scan {
        bool valid = false;
        std::vector<SceneMeshRenderer::Vertex> triangles;
        std::optional<std::vector<Surface>> surfaces;  // only looked for while choosing one
        SceneMesh::Timing timing;
        double readTime = 0, findTime = 0;  // seconds
    };
    struct Frame {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
    };

    // Where a terrain would go if the user chose the point they are aiming at.
    struct Placement {
        XrPosef pose{};
        float width = 0, depth = 0;
    };

    enum class Target { None, Terrain, Surface, TooSmall, Panel };  // TooSmall: a surface without room for a terrain
    struct Aim {
        Target target = Target::None;
        XrVector3f origin{}, point{};
        Placement placement;     // for Target::Surface
        XrVector2f onPanel{};    // for Target::Panel
    };

    struct Hand {
        const char* name = "";
        XrPath path = XR_NULL_PATH;
        XrSpace aimSpace = XR_NULL_HANDLE;
        Aim aim;                 // the target is fixed while pinching, because pinching moves the hand
        bool pinching = false;
        bool ready = false;      // runtime judged the hand to be posed for pinching
        bool used = false;       // this pinch has already triggered
        XrTime pinchStart = 0;
        XrDuration held = 0;
        float pinch = 0;         // how far the fingers are closed, from 0 to 1
        XrTime closing = 0;      // since when they have been closing on the panel, or 0
    };

    void createInstance();
    void createSession();
    void createActions();
    void createSwapchain();
    void createFramebuffers();
    void pollXrEvents();
    void onSessionState(XrSessionState state);
    void pollInput(XrTime displayTime);
    void updateAims(XrTime displayTime);
    void updateHand(Hand& hand, XrTime displayTime);
    void updateHud();
    Hud::Model hudModel();
    std::vector<uint8_t> readAsset(const char* name) const;
    struct Ray { XrVector3f origin, direction; };
    std::optional<Ray> aimRay(const Hand& hand, XrTime displayTime) const;
    Aim findTarget(const Hand& hand, XrTime displayTime) const;
    void onAppCommand(int32_t command);
    void startSensing();
    void updateAnchor(XrTime displayTime);
    void updateOccluderBase();
    void placeTerrain(const Placement& placement, XrTime displayTime);
    void placeFloatingTerrain();
    void regrow();
    void undo();
    void remember() { m_history.record({m_settings, m_terrain->seed()}); }
    void chooseAnotherSurface();
    void setTerrain(float width, float depth, const XrPosef& pose);
    void updateSurfaces(XrTime displayTime);
    Mat4 terrainToWorld() const { return ::terrainToWorld(m_terrainPose, *m_terrain); }
    LiveDepth::Base terrainBase() const;
    void buildOverlay(const XrPosef& head);
    const char* hint(XrVector3f eye) const;
    void updateHint(const XrPosef& head);
    void addLabel(XrVector3f position, XrVector3f eye, float size, const std::string& text, Color color);
    void logInteractionProfiles();
    void renderFrame();
    bool renderViews(XrTime displayTime, std::array<XrCompositionLayerProjectionView, 2>& layerViews);
    void logFrameRate();
    void startDepthSensor();
    bool ask(const char* permission, uint32_t& requests);
    void updateLiveDepth(XrTime displayTime);

    android_app* m_app;
    XrInstance m_instance = XR_NULL_HANDLE;
    XrSystemId m_system = XR_NULL_SYSTEM_ID;
    XrSession m_session = XR_NULL_HANDLE;
    XrSpace m_space = XR_NULL_HANDLE, m_viewSpace = XR_NULL_HANDLE;
    XrActionSet m_actionSet = XR_NULL_HANDLE;
    XrAction m_pinch = XR_NULL_HANDLE, m_pinchReady = XR_NULL_HANDLE, m_aim = XR_NULL_HANDLE;
    std::array<Hand, 2> m_hands;
    Hand* m_activeHand = nullptr;  // the only one that can point and choose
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

    std::unique_ptr<SceneMesh> m_sceneMesh;  // null until the user allows it
    std::unique_ptr<DepthSensor> m_depthSensor;
    std::unique_ptr<HandOccluder> m_handOccluder;  // null until the user allows it
    bool m_depthSupported = false, m_handsSupported = false;
    bool m_useDepth = true;
    struct { std::vector<float> ages, costs; uint32_t images = 0, missing = 0; float known = 0; XrTime last = 0; } m_depthStats;
    std::future<Scan> m_scan;                // running in the background; it alone uses m_sceneMesh
    std::vector<Surface> m_surfaces;
    SceneMesh::Timing m_meshTiming;  // since the last log
    PFN_xrCreateAnchorSpaceANDROID m_createAnchor = nullptr;  // null if the headset has no anchors
    bool m_handInteraction = false;  // whether it recognises pinches
    bool m_meshingSupported = false;
    bool m_prompting = false;  // a permission prompt is open
    uint32_t m_roomRequests = 0, m_handRequests = 0;
    double m_lastMeshTime = 0, m_lastMeshLog = 0;

    std::unique_ptr<Terrain> m_terrain;  // null while the user is choosing a surface
    XrPosef m_terrainPose{};             // centre of the terrain's base, +y up
    XrSpace m_terrainAnchor = XR_NULL_HANDLE;
    bool m_growing = false;
    bool m_heightsChanged = false;
    GeneratorSettings m_settings;
    History m_history;                   // also of terrains on other surfaces
    Hud m_hud;
    bool m_showWireframe = false;        // of the room, while there is a terrain

    std::unique_ptr<LiveDepth> m_liveDepth;
    std::unique_ptr<TerrainRenderer> m_terrainRenderer;
    std::unique_ptr<OverlayRenderer> m_overlay;
    std::unique_ptr<SceneMeshRenderer> m_sceneMeshRenderer;
    // A line of text in front of the user, which follows when they look away.
    std::optional<XrVector3f> m_hintPlace;
    bool m_hintFollows = false, m_explained = false;
    double m_lastHintTime = 0, m_lastAimed = 0, m_explainUntil = 0;

    uint32_t m_framesSinceLog = 0;
    double m_lastLogTime = 0;
};
