#pragma once
#include "VulkanContext.h"

// Creates the Vulkan objects through OpenXR, on the device that the headset uses.
class XrVulkanPlatform : public VulkanPlatform {
public:
    XrVulkanPlatform(XrInstance xr, XrSystemId system) : m_xr(xr), m_system(system) {}
    VkInstance createInstance(const VkInstanceCreateInfo& info) override;
    VkPhysicalDevice choosePhysicalDevice(VkInstance instance) override;
    VkDevice createDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo& info) override;

private:
    XrInstance m_xr;
    XrSystemId m_system;
};
