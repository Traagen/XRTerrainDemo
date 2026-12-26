#pragma once
#include "DepthSensor.h"
#include "Terrain.h"
#include "VulkanContext.h"
#include "XrMath.h"
#include <android/asset_manager.h>
#include <array>
#include <deque>
#include <vector>

constexpr uint32_t kFramesInFlight = 2;

// Draws a Terrain as a grid displaced in the vertex shader, to both eyes in one pass.
class TerrainRenderer {
public:
    TerrainRenderer(const VulkanContext& vk, AAssetManager* assets, VkRenderPass renderPass,
                    VkSampleCountFlagBits samples);
    ~TerrainRenderer();
    TerrainRenderer(const TerrainRenderer&) = delete;
    TerrainRenderer& operator=(const TerrainRenderer&) = delete;

    // Builds the grid for a terrain of a new size. Waits for the GPU, so expect a short hitch.
    void setTerrain(const Terrain& terrain);
    // Copies the heights to the GPU. Call outside a render pass, once per changed frame.
    void upload(VkCommandBuffer cmd, uint32_t frame, const Terrain& terrain);
    // Adds a live depth image to the last few, which together decide where real objects hide the terrain.
    // The time is any steady clock in seconds. What the depth
    // shows around the balls is replaced by what is beside them.
    void addDepthImage(const DepthSensor::Image& image, double time, const std::vector<DepthSensor::Ball>& leaveOut);
    // Prepares the images for this frame. Without recent ones nothing is hidden, and it returns false.
    bool setDepthImages(uint32_t frame, double time, const Mat4& terrainToWorld, const Terrain& terrain);
    void draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& modelViewProjection) const;

private:
    void destroyTerrain();
    void createGrid(const Terrain& terrain);
    void createHeightmap(const Terrain& terrain);
    void loadDiffuse(AAssetManager* assets);
    void createDescriptors();
    void bindImage(uint32_t binding, VkSampler sampler, VkImageView view) const;
    void createPipeline(VkRenderPass renderPass, VkSampleCountFlagBits samples);

    static constexpr uint32_t kDepthImages = 6;                            // as in terrain.vert
    static constexpr uint32_t kDepthSlots = kDepthImages + kFramesInFlight;  // the GPU may still be reading older ones
    struct DepthImage {
        DepthSensor::Image image;  // its depths are in the buffer
        double added = 0;
        uint32_t slot = 0;
    };

    const VulkanContext& m_vk;
    uint32_t m_indexCount = 0;
    Buffer m_vertices, m_indices;
    std::array<Buffer, kFramesInFlight> m_staging;
    Image m_heightmap, m_diffuse;
    std::array<Buffer, kFramesInFlight> m_depthHeaders;
    Buffer m_depths;
    std::deque<DepthImage> m_depthImages;  // newest first
    uint32_t m_nextDepthSlot = 0;
    VkSampler m_heightSampler = VK_NULL_HANDLE, m_diffuseSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kFramesInFlight> m_sets{};
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};
