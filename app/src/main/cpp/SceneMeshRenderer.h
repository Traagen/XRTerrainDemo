#pragma once
#include "LiveDepth.h"
#include "OverlayRenderer.h"
#include "SceneMesh.h"
#include <optional>

// Draws the room mesh, either as a wireframe with level upward-facing triangles in green, or
// invisibly so that real objects hide the terrain behind them.
class SceneMeshRenderer {
public:
    SceneMeshRenderer(const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples, VkDescriptorSetLayout depthLayout);
    ~SceneMeshRenderer();
    SceneMeshRenderer(const SceneMeshRenderer&) = delete;
    SceneMeshRenderer& operator=(const SceneMeshRenderer&) = delete;

    struct Vertex { XrVector3f position; Color color; };
    // Leaves out the surface under the terrain, because its bumps would cover the terrain.
    using Base = LiveDepth::Base;

    // Can run on any thread.
    static std::vector<Vertex> buildTriangles(const std::vector<SceneMesh::Submesh>& submeshes);
    void setTriangles(std::vector<Vertex> triangles);
    void setBase(const std::optional<Base>& base);

    uint32_t drawWireframe(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection);
    // The set comes from LiveDepth, and leaves out what is no longer there.
    uint32_t drawOccluder(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection, VkDescriptorSet depth);
    // The mesh without the surface under the terrain.
    LiveDepth::Triangles occluder();

private:
    static constexpr size_t kMaxVertices = 3 * 150'000;

    uint32_t draw(VkCommandBuffer cmd, uint32_t frame);
    void refresh();

    const VulkanContext& m_vk;
    std::vector<Vertex> m_triangles, m_visible;  // all, and without the surface under the terrain
    LiveDepth::Triangles m_positions;           // of the visible ones
    bool m_changed = true;
    std::array<Buffer, kFramesInFlight> m_vertices;
    std::array<bool, kFramesInFlight> m_stale{};
    std::optional<Base> m_base;
    VkPipelineLayout m_layout = VK_NULL_HANDLE, m_occluderLayout = VK_NULL_HANDLE;
    VkPipeline m_wireframe = VK_NULL_HANDLE, m_occluder = VK_NULL_HANDLE;
};
