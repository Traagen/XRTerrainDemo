#include "XrVulkanPlatform.h"

VkInstance XrVulkanPlatform::createInstance(const VkInstanceCreateInfo& info) {
    // OpenXR requires this call before the graphics device is created.
    XrGraphicsRequirementsVulkan2KHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    XR_CHECK(xrFunction<PFN_xrGetVulkanGraphicsRequirements2KHR>(m_xr, "xrGetVulkanGraphicsRequirements2KHR")(m_xr, m_system, &requirements));

    XrVulkanInstanceCreateInfoKHR xrInfo{XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    xrInfo.systemId = m_system;
    xrInfo.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xrInfo.vulkanCreateInfo = &info;
    VkInstance instance = VK_NULL_HANDLE;
    VkResult result = VK_SUCCESS;
    XR_CHECK(xrFunction<PFN_xrCreateVulkanInstanceKHR>(m_xr, "xrCreateVulkanInstanceKHR")(m_xr, &xrInfo, &instance, &result));
    VK_CHECK(result);
    return instance;
}

VkPhysicalDevice XrVulkanPlatform::choosePhysicalDevice(VkInstance instance) {
    XrVulkanGraphicsDeviceGetInfoKHR info{XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    info.systemId = m_system;
    info.vulkanInstance = instance;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    XR_CHECK(xrFunction<PFN_xrGetVulkanGraphicsDevice2KHR>(m_xr, "xrGetVulkanGraphicsDevice2KHR")(m_xr, &info, &physicalDevice));
    return physicalDevice;
}

VkDevice XrVulkanPlatform::createDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo& info) {
    XrVulkanDeviceCreateInfoKHR xrInfo{XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    xrInfo.systemId = m_system;
    xrInfo.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    xrInfo.vulkanPhysicalDevice = physicalDevice;
    xrInfo.vulkanCreateInfo = &info;
    VkDevice device = VK_NULL_HANDLE;
    VkResult result = VK_SUCCESS;
    XR_CHECK(xrFunction<PFN_xrCreateVulkanDeviceKHR>(m_xr, "xrCreateVulkanDeviceKHR")(m_xr, &xrInfo, &device, &result));
    VK_CHECK(result);
    return device;
}
