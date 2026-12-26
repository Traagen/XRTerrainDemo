#pragma once
#include "OverlayRenderer.h"
#include "SceneMesh.h"

// Draws the room mesh as a wireframe, with level upward-facing triangles in green.
class SceneMeshRenderer {
public:
    SceneMeshRenderer(const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples);
    ~SceneMeshRenderer();
    SceneMeshRenderer(const SceneMeshRenderer&) = delete;
    SceneMeshRenderer& operator=(const SceneMeshRenderer&) = delete;

    void setMesh(const std::vector<SceneMesh::Submesh>& submeshes);
    void draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection);

private:
    struct Vertex { XrVector3f position; Color color; };
    static constexpr size_t kMaxVertices = 3 * 150'000;

    const VulkanContext& m_vk;
    std::vector<Vertex> m_triangles;
    std::array<Buffer, kFramesInFlight> m_vertices;
    std::array<bool, kFramesInFlight> m_stale{};
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};
