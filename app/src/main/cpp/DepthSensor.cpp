#include "DepthSensor.h"
#include <algorithm>

bool DepthSensor::isSupported(XrInstance instance, XrSystemId system) {
    XrSystemDepthTrackingPropertiesANDROID depth{XR_TYPE_SYSTEM_DEPTH_TRACKING_PROPERTIES_ANDROID};
    XrSystemProperties properties{XR_TYPE_SYSTEM_PROPERTIES, &depth};
    XR_CHECK(xrGetSystemProperties(instance, system, &properties));
    return depth.supportsDepthTracking;
}

DepthSensor::DepthSensor(XrInstance instance, XrSession session, bool smooth)
    : m_destroy(xrFunction<PFN_xrDestroyDepthSwapchainANDROID>(instance, "xrDestroyDepthSwapchainANDROID")),
      m_acquire(xrFunction<PFN_xrAcquireDepthSwapchainImagesANDROID>(instance, "xrAcquireDepthSwapchainImagesANDROID")),
      m_smooth(smooth) {
    const auto enumerate = xrFunction<PFN_xrEnumerateDepthResolutionsANDROID>(instance, "xrEnumerateDepthResolutionsANDROID");
    uint32_t count = 0;
    XR_CHECK(enumerate(session, 0, &count, nullptr));
    std::vector<XrDepthCameraResolutionANDROID> resolutions(count);
    XR_CHECK(enumerate(session, count, &count, resolutions.data()));
    if (resolutions.empty()) FATAL("No depth resolutions");
    const auto best = *std::max_element(resolutions.begin(), resolutions.end());
    m_resolution = 80u << best;

    XrDepthSwapchainCreateInfoANDROID info{XR_TYPE_DEPTH_SWAPCHAIN_CREATE_INFO_ANDROID};
    info.resolution = best;
    info.createFlags = smooth ? XR_DEPTH_SWAPCHAIN_CREATE_SMOOTH_DEPTH_IMAGE_BIT_ANDROID : XR_DEPTH_SWAPCHAIN_CREATE_RAW_DEPTH_IMAGE_BIT_ANDROID;
    XR_CHECK(xrFunction<PFN_xrCreateDepthSwapchainANDROID>(instance, "xrCreateDepthSwapchainANDROID")(session, &info, &m_swapchain));

    const auto images = xrFunction<PFN_xrEnumerateDepthSwapchainImagesANDROID>(instance, "xrEnumerateDepthSwapchainImagesANDROID");
    XR_CHECK(images(m_swapchain, 0, &count, nullptr));
    m_images.resize(count, {XR_TYPE_DEPTH_SWAPCHAIN_IMAGE_ANDROID});
    XR_CHECK(images(m_swapchain, count, &count, m_images.data()));
    LOGI("Live depth on, %u x %u, %s", m_resolution, m_resolution, smooth ? "smoothed" : "raw");
}

DepthSensor::~DepthSensor() { m_destroy(m_swapchain); }

DepthSensor::Image DepthSensor::acquire(XrSpace space, XrTime displayTime) {
    XrDepthAcquireInfoANDROID info{XR_TYPE_DEPTH_ACQUIRE_INFO_ANDROID};
    info.space = space;
    info.displayTime = displayTime;
    XrDepthAcquireResultANDROID acquired{XR_TYPE_DEPTH_ACQUIRE_RESULT_ANDROID};
    for (auto& view : acquired.views) view.type = XR_TYPE_DEPTH_VIEW_ANDROID;
    const XrResult result = m_acquire(m_swapchain, &info, &acquired);
    if (result != m_lastResult) LOGI("Live depth result %d", result);
    m_lastResult = result;
    if (result != XR_SUCCESS || acquired.acquiredIndex >= m_images.size()) return {};

    const XrDepthSwapchainImageANDROID& source = m_images[acquired.acquiredIndex];
    Image image;
    image.depths = m_smooth ? source.smoothDepthImage : source.rawDepthImage;
    image.resolution = m_resolution;
    for (int eye = 0; eye < 2; ++eye) {
        image.poses[eye] = acquired.views[eye].pose;
        image.fovs[eye] = acquired.views[eye].fov;
    }
    image.captured = acquired.exposureTimestamp;
    return image;
}
