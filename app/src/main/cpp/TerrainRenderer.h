#pragma once
#include "Terrain.h"
#include "TerrainLighting.h"
#include "VulkanContext.h"
#include "XrMath.h"
#include <array>
#include <cstdint>
#include <vector>

// Terrain space is z up with its origin at a corner. The pose is y up, at the centre of the base.
Mat4 terrainToWorld(const XrPosef& pose, const Terrain& terrain);

// Draws a Terrain as a grid displaced in the vertex shader, to both eyes in one pass.
class TerrainRenderer {
public:
    // Takes the contents of the two material files, which tools/pack_materials.py makes.
    TerrainRenderer(const VulkanContext& vk, const std::vector<uint8_t>& materialColor, const std::vector<uint8_t>& materialSurface,
                    VkRenderPass renderPass, VkSampleCountFlagBits samples, VkDescriptorSetLayout depthLayout);
    ~TerrainRenderer();
    TerrainRenderer(const TerrainRenderer&) = delete;
    TerrainRenderer& operator=(const TerrainRenderer&) = delete;

    // Builds the grid for a terrain of a new size. Waits for the GPU, so expect a short hitch.
    void setTerrain(const Terrain& terrain);
    // Lights the terrain and copies it to the GPU. Call outside a render pass, once per changed frame.
    void upload(VkCommandBuffer cmd, uint32_t frame, const Terrain& terrain);
    // The set comes from LiveDepth, and hides the terrain behind things that the room mesh lacks.
    void draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& modelViewProjection, VkDescriptorSet depth) const;

private:
    void destroyTerrain();
    void createGrid(const Terrain& terrain);
    void createMaps(const Terrain& terrain);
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
    TerrainLighting m_lighting;
    std::vector<uint32_t> m_lightTexels, m_groundTexels, m_iceTexels, m_landmarkTexels;
    VkSampler m_mapSampler = VK_NULL_HANDLE, m_materialSampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kFramesInFlight> m_sets{};
    VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};
