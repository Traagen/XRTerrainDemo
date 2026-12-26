#pragma once
#include <openxr/openxr.h>

// XR_ANDROID_depth_texture, which the Khronos headers don't include. Declarations are from
// https://developer.android.com/develop/xr/openxr/extensions/XR_ANDROID_depth_texture. That page
// has no numeric values, so they come from the runtime (xrStructureTypeToString on an XREAL Aura).
#define XR_ANDROID_DEPTH_TEXTURE_EXTENSION_NAME "XR_ANDROID_depth_texture"

constexpr XrStructureType XR_TYPE_DEPTH_SWAPCHAIN_CREATE_INFO_ANDROID = XrStructureType(1000702000);
constexpr XrStructureType XR_TYPE_DEPTH_VIEW_ANDROID = XrStructureType(1000702001);
constexpr XrStructureType XR_TYPE_DEPTH_ACQUIRE_INFO_ANDROID = XrStructureType(1000702002);
constexpr XrStructureType XR_TYPE_DEPTH_ACQUIRE_RESULT_ANDROID = XrStructureType(1000702003);
constexpr XrStructureType XR_TYPE_SYSTEM_DEPTH_TRACKING_PROPERTIES_ANDROID = XrStructureType(1000702004);
constexpr XrStructureType XR_TYPE_DEPTH_SWAPCHAIN_IMAGE_ANDROID = XrStructureType(1000702005);
constexpr XrResult XR_ERROR_DEPTH_NOT_AVAILABLE_ANDROID = XrResult(-1000702000);

XR_DEFINE_HANDLE(XrDepthSwapchainANDROID)

typedef enum XrDepthCameraResolutionANDROID {
    XR_DEPTH_CAMERA_RESOLUTION_80x80_ANDROID = 0,
    XR_DEPTH_CAMERA_RESOLUTION_160x160_ANDROID = 1,
    XR_DEPTH_CAMERA_RESOLUTION_320x320_ANDROID = 2,
    XR_DEPTH_CAMERA_RESOLUTION_MAX_ENUM_ANDROID = 0x7FFFFFFF
} XrDepthCameraResolutionANDROID;

typedef XrFlags64 XrDepthSwapchainCreateFlagsANDROID;
static const XrDepthSwapchainCreateFlagsANDROID XR_DEPTH_SWAPCHAIN_CREATE_SMOOTH_DEPTH_IMAGE_BIT_ANDROID = 0x00000001;
static const XrDepthSwapchainCreateFlagsANDROID XR_DEPTH_SWAPCHAIN_CREATE_RAW_DEPTH_IMAGE_BIT_ANDROID = 0x00000004;

typedef struct XrSystemDepthTrackingPropertiesANDROID {
    XrStructureType type;
    void* next;
    XrBool32 supportsDepthTracking;
} XrSystemDepthTrackingPropertiesANDROID;

typedef struct XrDepthSwapchainCreateInfoANDROID {
    XrStructureType type;
    const void* next;
    XrDepthCameraResolutionANDROID resolution;
    XrDepthSwapchainCreateFlagsANDROID createFlags;
} XrDepthSwapchainCreateInfoANDROID;

typedef struct XrDepthSwapchainImageANDROID {
    XrStructureType type;
    void* next;
    const float* rawDepthImage;
    const uint8_t* rawDepthConfidenceImage;
    const float* smoothDepthImage;
    const uint8_t* smoothDepthConfidenceImage;
} XrDepthSwapchainImageANDROID;

typedef struct XrDepthAcquireInfoANDROID {
    XrStructureType type;
    const void* next;
    XrSpace space;
    XrTime displayTime;
} XrDepthAcquireInfoANDROID;

typedef struct XrDepthViewANDROID {
    XrStructureType type;
    const void* next;
    XrFovf fov;
    XrPosef pose;
} XrDepthViewANDROID;

typedef struct XrDepthAcquireResultANDROID {
    XrStructureType type;
    const void* next;
    uint32_t acquiredIndex;
    XrTime exposureTimestamp;
    XrDepthViewANDROID views[2];
} XrDepthAcquireResultANDROID;

typedef XrResult (XRAPI_PTR *PFN_xrCreateDepthSwapchainANDROID)(XrSession session, const XrDepthSwapchainCreateInfoANDROID* createInfo, XrDepthSwapchainANDROID* swapchain);
typedef XrResult (XRAPI_PTR *PFN_xrDestroyDepthSwapchainANDROID)(XrDepthSwapchainANDROID swapchain);
typedef XrResult (XRAPI_PTR *PFN_xrEnumerateDepthSwapchainImagesANDROID)(XrDepthSwapchainANDROID depthSwapchain, uint32_t depthImageCapacityInput, uint32_t* depthImageCountOutput, XrDepthSwapchainImageANDROID* depthImages);
typedef XrResult (XRAPI_PTR *PFN_xrEnumerateDepthResolutionsANDROID)(XrSession session, uint32_t resolutionCapacityInput, uint32_t* resolutionCountOutput, XrDepthCameraResolutionANDROID* resolutions);
typedef XrResult (XRAPI_PTR *PFN_xrAcquireDepthSwapchainImagesANDROID)(XrDepthSwapchainANDROID depthSwapchain, const XrDepthAcquireInfoANDROID* acquireInfo, XrDepthAcquireResultANDROID* acquireResult);
