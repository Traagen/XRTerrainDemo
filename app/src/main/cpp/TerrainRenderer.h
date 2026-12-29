#pragma once
#include "GrowingTerrain.h"
#include "VulkanContext.h"
#include "XrMath.h"
#include <array>
#include <cstdint>
#include <vector>

// Terrain space is z up with its origin at a corner. The pose is y up, at the centre of the base.
Mat4 terrainToWorld(const XrPosef& pose, const GrowingTerrain& terrain);

// Draws a terrain as a grid displaced in the vertex shader, to both eyes in one pass.
class TerrainRenderer {
public:
    // Takes the contents of the two material files, which tools/pack_materials.py makes.
    TerrainRenderer(const VulkanContext& vk, const std::vector<uint8_t>& materialColor, const std::vector<uint8_t>& materialSurface,
                    VkRenderPass renderPass, VkSampleCountFlagBits samples, VkDescriptorSetLayout depthLayout);
    ~TerrainRenderer();
    TerrainRenderer(const TerrainRenderer&) = delete;
    TerrainRenderer& operator=(const TerrainRenderer&) = delete;

    // Builds the grid for a terrain of a new size. Waits for the GPU, so expect a short hitch.
    void setTerrain(const GrowingTerrain& terrain);
    // Copies what the terrain shows to the GPU. Call outside a render pass, once per changed frame.
    void upload(VkCommandBuffer cmd, uint32_t frame, const GrowingTerrain& terrain);
    // The set comes from LiveDepth, and hides the terrain behind things that the room mesh lacks.
    // Returns how many triangles it draws for each eye, as the other renderers do.
    uint32_t draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& modelViewProjection, VkDescriptorSet depth) const;

private:
    void destroyTerrain();
    void createGrid(const GrowingTerrain& terrain);
    void createMaps(const GrowingTerrain& terrain);
    Image loadMaterials(const std::vector<uint8_t>& file) const;
    void createDescriptors();
    void bindImage(uint32_t binding, VkSampler sampler, VkImageView view) const;
    void createPipeline(VkRenderPass renderPass, VkSampleCountFlagBits samples, VkDescriptorSetLayout depthLayout);

    const VulkanContext& m_vk;
    uint32_t m_indexCount = 0;
    Buffer m_vertices, m_indices;
    std::array<Buffer, kFramesInFlight> m_staging, m_shading;
    Image m_heightmap, m_light, m_ground, m_ice, m_landmarks, m_materialColor, m_materialSurface;
    float m_heightScale = 1, m_wind[2]{}, m_sandy = 0;
    VkSampler m_mapSampler = VK_NULL_HANDLE, m_materialSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kFramesInFlight> m_sets{};
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};
