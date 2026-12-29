#include "SceneMeshRenderer.h"
#include <algorithm>
#include <utility>

namespace {
const uint32_t kVertexShader[] = {
#include "solid.vert.inc"
};
const uint32_t kFragmentShader[] = {
#include "solid.frag.inc"
};
const uint32_t kOccluderVertexShader[] = {
#include "occluder.vert.inc"
};
const uint32_t kOccluderFragmentShader[] = {
#include "occluder.frag.inc"
};
constexpr Color kLevel{0.1f, 0.9f, 0.3f, 0.6f}, kOther{0.3f, 0.3f, 0.5f, 0.25f};
// The surface under a terrain is also left out for a margin around it, but only where it is fairly
// level, to keep objects beside it.
constexpr float kBaseNormal = 0.8f;
constexpr float kLevelNormal = 0.95f;  // about 18 degrees from vertical
}

SceneMeshRenderer::SceneMeshRenderer(const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples, VkDescriptorSetLayout depthLayout) : m_vk(vk) {
    for (auto& b : m_vertices) b = vk.createMappedBuffer(kMaxVertices * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);

    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Mat4) * 2};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(vk.device, &layout, nullptr, &m_layout));
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &depthLayout;
    VK_CHECK(vkCreatePipelineLayout(vk.device, &layout, nullptr, &m_occluderLayout));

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
    m_wireframe = vk.createPipeline(desc);
    desc.blend = desc.wireframe = false;
    desc.depthOnly = true;
    desc.layout = m_occluderLayout;
    desc.vertexShader = {kOccluderVertexShader, sizeof(kOccluderVertexShader)};
    desc.fragmentShader = {kOccluderFragmentShader, sizeof(kOccluderFragmentShader)};
    desc.attributes.resize(1);
    m_occluder = vk.createPipeline(desc);
}

SceneMeshRenderer::~SceneMeshRenderer() {
    vkDestroyPipeline(m_vk.device, m_wireframe, nullptr);
    vkDestroyPipeline(m_vk.device, m_occluder, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_layout, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_occluderLayout, nullptr);
    for (auto& b : m_vertices) m_vk.destroy(b);
}

std::vector<SceneMeshRenderer::Vertex> SceneMeshRenderer::buildTriangles(const std::vector<SceneMesh::Submesh>& submeshes) {
    std::vector<Vertex> triangles;
    std::vector<XrVector3f> positions;
    std::vector<float> up;
    for (const auto& m : submeshes) {
        const Mat4 toWorld = fromPose(m.pose);
        positions.clear();
        up.clear();
        for (const auto& p : m.positions) positions.push_back(transformPoint(toWorld, p));
        for (const auto& n : m.normals) up.push_back(transformDirection(toWorld, n).y);
        for (size_t i = 0; i + 2 < m.indices.size() && triangles.size() + 3 <= kMaxVertices; i += 3) {
            const uint32_t a = m.indices[i], b = m.indices[i + 1], c = m.indices[i + 2];
            const Color color = up[a] + up[b] + up[c] > 3 * kLevelNormal ? kLevel : kOther;
            for (uint32_t v : {a, b, c}) triangles.push_back({positions[v], color});
        }
    }
    return triangles;
}

void SceneMeshRenderer::setTriangles(std::vector<Vertex> triangles) {
    m_triangles = std::move(triangles);
    m_changed = true;
}

void SceneMeshRenderer::setBase(const std::optional<Base>& base) {
    m_base = base;
    m_changed = true;
}

void SceneMeshRenderer::refresh() {
    if (!m_changed) return;
    m_changed = false;
    m_stale.fill(true);
    auto isBase = [&](const Vertex* t) {
        const float up = normalize(cross(t[1].position - t[0].position, t[2].position - t[0].position)).y;
        const float margin = up > kBaseNormal ? Base::kMargin : 0;
        return std::any_of(t, t + 3, [&](const Vertex& v) { return m_base->contains(v.position, margin); });
    };
    m_visible.clear();
    for (size_t i = 0; i < m_triangles.size(); i += 3) {
        const Vertex* t = &m_triangles[i];
        if (!m_base || !isBase(t)) m_visible.insert(m_visible.end(), t, t + 3);
    }
    std::vector<XrVector3f> positions;
    positions.reserve(m_visible.size());
    for (const Vertex& v : m_visible) positions.push_back(v.position);
    m_positions = std::make_shared<const std::vector<XrVector3f>>(std::move(positions));
}

LiveDepth::Triangles SceneMeshRenderer::occluder() {
    refresh();
    return m_positions;
}

uint32_t SceneMeshRenderer::drawWireframe(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_wireframe);
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(viewProjection), viewProjection.data());
    return draw(cmd, frame);
}

uint32_t SceneMeshRenderer::drawOccluder(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection, VkDescriptorSet depth) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_occluder);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_occluderLayout, 0, 1, &depth, 0, nullptr);
    vkCmdPushConstants(cmd, m_occluderLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(viewProjection), viewProjection.data());
    return draw(cmd, frame);
}

uint32_t SceneMeshRenderer::draw(VkCommandBuffer cmd, uint32_t frame) {
    refresh();
    if (m_stale[frame]) {
        std::copy(m_visible.begin(), m_visible.end(), static_cast<Vertex*>(m_vertices[frame].mapped));
        m_stale[frame] = false;
    }
    if (m_visible.empty()) return 0;
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices[frame].handle, &offset);
    vkCmdDraw(cmd, uint32_t(m_visible.size()), 1, 0, 0);
    return uint32_t(m_visible.size() / 3);
}
