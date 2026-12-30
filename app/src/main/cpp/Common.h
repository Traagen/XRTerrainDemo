#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <cstdlib>

#ifdef __ANDROID__
#include <android/log.h>
#include <jni.h>
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "XRTerrain", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "XRTerrain", __VA_ARGS__)
#define FATAL(...) do { LOGE(__VA_ARGS__); std::abort(); } while (0)
#define XR_CHECK(call) do { XrResult r_ = (call); if (XR_FAILED(r_)) FATAL("%s:%d %s -> %d", __FILE__, __LINE__, #call, r_); } while (0)

template <typename F>
F xrFunction(XrInstance instance, const char* name) {
    F function = nullptr;
    XR_CHECK(xrGetInstanceProcAddr(instance, name, reinterpret_cast<PFN_xrVoidFunction*>(&function)));
    return function;
}
#else
// The Windows build has no OpenXR, but the shared code uses its math types, and the tests its mesh of the room.
struct XrUuid { uint8_t data[16]; };
using XrTime = int64_t;
struct XrVector2f { float x, y; };
struct XrVector3f { float x, y, z; };
struct XrQuaternionf { float x, y, z, w; };
struct XrPosef { XrQuaternionf orientation; XrVector3f position; };
struct XrFovf { float angleLeft, angleRight, angleUp, angleDown; };

void logLine(const char* format, ...);
[[noreturn]] void fatal(const char* format, ...);  // also shows the message
#define LOGI(...) logLine(__VA_ARGS__)
#define LOGE(...) logLine(__VA_ARGS__)
#define FATAL(...) fatal(__VA_ARGS__)
#endif

// Setup and rendering calls have no useful recovery path, so log where it failed and stop.
#define VK_CHECK(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) FATAL("%s:%d %s -> %d", __FILE__, __LINE__, #call, r_); } while (0)
