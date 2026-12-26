#pragma once
#include "Common.h"
#include <functional>
#include <vector>

constexpr uint32_t kFramesInFlight = 2;

struct Buffer {
    VkBuffer handle = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void* mapped = nullptr;
};

struct Image {
    VkImage handle = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
};

struct ImageDesc {
    VkFormat format;
    uint32_t width, height;
    uint32_t layers = 1, mips = 1;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    VkImageUsageFlags usage = 0;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageViewType viewType = VK_IMAGE_VIEW_TYPE_2D;
};

struct ShaderCode {
    const uint32_t* words = nullptr;
    size_t bytes = 0;
};

struct PipelineDesc {
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    ShaderCode vertexShader, fragmentShader;
    uint32_t vertexStride = 0;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkCullModeFlags cullMode = VK_CULL_MODE_BACK_BIT;
    bool blend = false;  // blended shapes are depth tested but don't write depth
    bool wireframe = false;
    bool depthOnly = false;  // hides what is behind without drawing anything
};

// The Vulkan device picked by the OpenXR runtime, plus small allocation helpers.
class VulkanContext {
public:
    VulkanContext(XrInstance xr, XrSystemId system);
    ~VulkanContext();
    VulkanContext(const VulkanContext&) = delete;
    VulkanContext& operator=(const VulkanContext&) = delete;

    Buffer createMappedBuffer(VkDeviceSize size, VkBufferUsageFlags usage) const;
    Image createImage(const ImageDesc& desc) const;
    VkPipeline createPipeline(const PipelineDesc& desc) const;
    void destroy(Buffer& buffer) const;
    void destroy(Image& image) const;
    // Records and submits commands, then waits for them. For loading only.
    void submitAndWait(const std::function<void(VkCommandBuffer)>& record) const;

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool commandPool = VK_NULL_HANDLE;

private:
    uint32_t memoryType(uint32_t allowed, VkMemoryPropertyFlags flags) const;
    VkDebugUtilsMessengerEXT m_messenger = VK_NULL_HANDLE;
};
