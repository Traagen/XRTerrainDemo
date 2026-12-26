#pragma once
#include "Common.h"
#include "DepthTextureAndroid.h"
#include <array>
#include <vector>

// Live distances to the real world as the headset sees it now, from XR_ANDROID_depth_texture.
// Needs the SCENE_UNDERSTANDING_FINE permission.
class DepthSensor {
public:
    struct Image {
        const float* depths = nullptr;  // metres; the left view then the right, top row first. 0 means unknown
        uint32_t resolution = 0;        // each view is this wide and high
        std::array<XrPosef, 2> poses{};
        std::array<XrFovf, 2> fovs{};
        XrTime captured = 0;
    };

    // The runtime gives either smoothed or raw depth, but not both at once. On the XREAL Aura, raw
    // has sharp edges and shows hands, at about 10 images a second. Smoothed comes at about 50, but
    // blurs edges over several centimetres and loses small objects.
    struct Ball { XrVector3f centre; float radius; };

    DepthSensor(XrInstance instance, XrSession session, bool smooth);
    ~DepthSensor();
    DepthSensor(const DepthSensor&) = delete;
    DepthSensor& operator=(const DepthSensor&) = delete;

    static bool isSupported(XrInstance instance, XrSystemId system);
    // The latest image, valid until the next call. Null depths if there is none yet.
    // Call at most once per frame, between xrBeginFrame and xrEndFrame.
    Image acquire(XrSpace space, XrTime displayTime);

private:
    XrDepthSwapchainANDROID m_swapchain = XR_NULL_HANDLE;
    PFN_xrDestroyDepthSwapchainANDROID m_destroy;
    PFN_xrAcquireDepthSwapchainImagesANDROID m_acquire;
    std::vector<XrDepthSwapchainImageANDROID> m_images;
    uint32_t m_resolution = 0;
    bool m_smooth;
    XrResult m_lastResult = XR_SUCCESS;
};
