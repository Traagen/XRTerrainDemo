#pragma once
#include <android/log.h>
#include <jni.h>
#include <vulkan/vulkan.h>
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <cstdlib>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "XRTerrain", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "XRTerrain", __VA_ARGS__)

// Setup and rendering calls have no useful recovery path, so log where it failed and stop.
#define FATAL(...) do { LOGE(__VA_ARGS__); std::abort(); } while (0)
#define VK_CHECK(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) FATAL("%s:%d %s -> %d", __FILE__, __LINE__, #call, r_); } while (0)
#define XR_CHECK(call) do { XrResult r_ = (call); if (XR_FAILED(r_)) FATAL("%s:%d %s -> %d", __FILE__, __LINE__, #call, r_); } while (0)

template <typename F>
F xrFunction(XrInstance instance, const char* name) {
    F function = nullptr;
    XR_CHECK(xrGetInstanceProcAddr(instance, name, reinterpret_cast<PFN_xrVoidFunction*>(&function)));
    return function;
}
