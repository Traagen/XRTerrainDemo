#include "SceneMeshRenderer.h"
#include <cstring>

namespace {
const uint32_t kVertexShader[] = {
#include "overlay.vert.inc"
};
const uint32_t kFragmentShader[] = {
#include "overlay.frag.inc"
};
constexpr Color kLevel{0.1f, 0.9f, 0.3f, 0.6f}, kOther{0.3f, 0.3f, 0.5f, 0.25f};
constexpr float kLevelNormal = 0.95f;  // about 18 degrees from vertical
}

SceneMeshRenderer::SceneMeshRenderer(const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples) : m_vk(vk) {
    for (auto& b : m_vertices) b = vk.createMappedBuffer(kMaxVertices * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);

    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Mat4) * 2};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(vk.device, &layout, nullptr, &m_layout));

    PipelineDesc desc;
    desc.renderPass = renderPass;
    desc.layout = m_layout;
    desc.samples = samples;
    desc.vertexShader = {kVertexShader, sizeof(kVertexShader)};
    desc.fragmentShader = {kFragmentShader, sizeof(kFragmentShader)};
    desc.vertexStride = sizeof(Vertex);
    desc.attributes = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
                       {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, color)}};
    desc.cullMode = VK_CULL_MODE_NONE;
    desc.blend = true;
    desc.wireframe = true;
    m_pipeline = vk.createPipeline(desc);
}

SceneMeshRenderer::~SceneMeshRenderer() {
    vkDestroyPipeline(m_vk.device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_layout, nullptr);
    for (auto& b : m_vertices) m_vk.destroy(b);
}

void SceneMeshRenderer::setMesh(const std::vector<SceneMesh::Submesh>& submeshes) {
    m_triangles.clear();
    std::vector<XrVector3f> positions;
    std::vector<float> up;
    for (const auto& m : submeshes) {
        const Mat4 toWorld = fromPose(m.pose);
        positions.clear();
        up.clear();
        for (const auto& p : m.positions) positions.push_back(transformPoint(toWorld, p));
        for (const auto& n : m.normals) up.push_back(transformDirection(toWorld, n).y);
        for (size_t i = 0; i + 2 < m.indices.size() && m_triangles.size() + 3 <= kMaxVertices; i += 3) {
            const uint32_t a = m.indices[i], b = m.indices[i + 1], c = m.indices[i + 2];
            const Color color = up[a] + up[b] + up[c] > 3 * kLevelNormal ? kLevel : kOther;
            for (uint32_t v : {a, b, c}) m_triangles.push_back({positions[v], color});
        }
    }
    m_stale.fill(true);
}

void SceneMeshRenderer::draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection) {
    if (m_triangles.empty()) return;
    if (m_stale[frame]) memcpy(m_vertices[frame].mapped, m_triangles.data(), m_triangles.size() * sizeof(Vertex));
    m_stale[frame] = false;
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(viewProjection), viewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices[frame].handle, &offset);
    vkCmdDraw(cmd, uint32_t(m_triangles.size()), 1, 0, 0);
}
