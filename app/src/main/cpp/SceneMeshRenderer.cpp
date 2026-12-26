#include "SceneMeshRenderer.h"
#include <algorithm>
#include <utility>

namespace {
const uint32_t kVertexShader[] = {
#include "overlay.vert.inc"
};
const uint32_t kFragmentShader[] = {
#include "overlay.frag.inc"
};
constexpr Color kLevel{0.1f, 0.9f, 0.3f, 0.6f}, kOther{0.3f, 0.3f, 0.5f, 0.25f};
// How far above and below its base the mesh under a terrain is left out. The surface is also left
// out for a margin around the terrain, but only where it is fairly level, to keep objects beside it.
constexpr float kBaseAbove = 0.12f, kBaseBelow = 0.1f, kBaseMargin = 0.1f, kBaseNormal = 0.8f;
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
    m_wireframe = vk.createPipeline(desc);
    desc.blend = desc.wireframe = false;
    desc.depthOnly = true;
    m_occluder = vk.createPipeline(desc);
}

SceneMeshRenderer::~SceneMeshRenderer() {
    vkDestroyPipeline(m_vk.device, m_wireframe, nullptr);
    vkDestroyPipeline(m_vk.device, m_occluder, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_layout, nullptr);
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
    m_stale.fill(true);
}

void SceneMeshRenderer::setBase(const std::optional<Base>& base) {
    m_base = base;
    m_stale.fill(true);
}

void SceneMeshRenderer::upload(uint32_t frame) {
    auto onBase = [&](const Vertex& v, float margin) {
        const XrVector3f p = transformPoint(m_base->worldToTerrain, v.position);  // z up, origin at a corner
        return p.x > -margin && p.x < m_base->width + margin && p.y > -margin && p.y < m_base->depth + margin &&
               p.z > -kBaseBelow && p.z < kBaseAbove;
    };
    auto isBase = [&](const Vertex* t) {
        const float up = normalize(cross(t[1].position - t[0].position, t[2].position - t[0].position)).y;
        const float margin = up > kBaseNormal ? kBaseMargin : 0;
        return onBase(t[0], margin) || onBase(t[1], margin) || onBase(t[2], margin);
    };
    auto* out = static_cast<Vertex*>(m_vertices[frame].mapped);
    uint32_t count = 0;
    for (size_t i = 0; i < m_triangles.size(); i += 3) {
        const Vertex* t = &m_triangles[i];
        if (m_base && isBase(t)) continue;
        std::copy_n(t, 3, out + count);
        count += 3;
    }
    m_counts[frame] = count;
    m_stale[frame] = false;
}

void SceneMeshRenderer::drawWireframe(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection) {
    draw(m_wireframe, cmd, frame, viewProjection);
}

void SceneMeshRenderer::drawOccluder(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection) {
    draw(m_occluder, cmd, frame, viewProjection);
}

void SceneMeshRenderer::draw(VkPipeline pipeline, VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection) {
    if (m_stale[frame]) upload(frame);
    if (m_counts[frame] == 0) return;
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(viewProjection), viewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices[frame].handle, &offset);
    vkCmdDraw(cmd, m_counts[frame], 1, 0, 0);
}
