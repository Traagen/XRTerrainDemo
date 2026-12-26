#pragma once
#include "OverlayRenderer.h"
#include "SceneMesh.h"
#include <optional>

// Draws the room mesh, either as a wireframe with level upward-facing triangles in green, or
// invisibly so that real objects hide the terrain behind them.
class SceneMeshRenderer {
public:
    SceneMeshRenderer(const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples);
    ~SceneMeshRenderer();
    SceneMeshRenderer(const SceneMeshRenderer&) = delete;
    SceneMeshRenderer& operator=(const SceneMeshRenderer&) = delete;

    struct Vertex { XrVector3f position; Color color; };
    // The terrain's base. The surface it stands on is left out, because its bumps would cover the terrain.
    struct Base { Mat4 worldToTerrain; float width, depth; };

    // Can run on any thread.
    static std::vector<Vertex> buildTriangles(const std::vector<SceneMesh::Submesh>& submeshes);
    void setTriangles(std::vector<Vertex> triangles);
    void setBase(const std::optional<Base>& base);

    void drawWireframe(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection);
    void drawOccluder(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection);

private:
    static constexpr size_t kMaxVertices = 3 * 150'000;

    void draw(VkPipeline pipeline, VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection);
    void upload(uint32_t frame);

    const VulkanContext& m_vk;
    std::vector<Vertex> m_triangles;
    std::array<Buffer, kFramesInFlight> m_vertices;
    std::array<uint32_t, kFramesInFlight> m_counts{};
    std::array<bool, kFramesInFlight> m_stale{};
    std::optional<Base> m_base;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_wireframe = VK_NULL_HANDLE, m_occluder = VK_NULL_HANDLE;
};
