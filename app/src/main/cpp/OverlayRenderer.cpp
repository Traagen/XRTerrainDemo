#include "OverlayRenderer.h"
#include <algorithm>
#include <cstring>

namespace {
const uint32_t kVertexShader[] = {
#include "overlay.vert.inc"
};
const uint32_t kFragmentShader[] = {
#include "overlay.frag.inc"
};
}

OverlayRenderer::OverlayRenderer(const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples) : m_vk(vk) {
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
    m_pipeline = vk.createPipeline(desc);
}

OverlayRenderer::~OverlayRenderer() {
    vkDestroyPipeline(m_vk.device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_layout, nullptr);
    for (auto& b : m_vertices) m_vk.destroy(b);
}

void OverlayRenderer::addQuad(XrVector3f a, XrVector3f b, XrVector3f c, XrVector3f d, Color ab, Color cd) {
    if (m_shapes.size() + 6 > kMaxVertices) return;
    m_shapes.insert(m_shapes.end(), {{a, ab}, {b, ab}, {c, cd}, {a, ab}, {c, cd}, {d, cd}});
}

void OverlayRenderer::addRectangle(const XrPosef& pose, float width, float depth, float border, Color fill, Color edge) {
    const float x = width / 2, z = depth / 2;
    auto at = [&](float px, float pz) { return transform(pose, {px, 0, pz}); };
    auto quad = [&](float x0, float z0, float x1, float z1, Color c) { addQuad(at(x0, z0), at(x1, z0), at(x1, z1), at(x0, z1), c, c); };
    quad(-x + border, -z + border, x - border, z - border, fill);
    quad(-x, -z, x, -z + border, edge);
    quad(-x, z - border, x, z, edge);
    quad(-x, -z + border, -x + border, z - border, edge);
    quad(x - border, -z + border, x, z - border, edge);
}

void OverlayRenderer::addOutline(const Surface& surface, float width, Color color) {
    const Mat4 toWorld = fromPose(surface.pose());
    std::vector<XrVector3f> inner, outer;
    for (const Surface::Outline& loop : surface.outlines()) {
        // Neighbouring segments share their end points, so that the line has no gaps or overlaps.
        const size_t count = loop.size();
        inner.clear();
        outer.clear();
        for (size_t i = 0; i < count; ++i) {
            const XrVector2f before = loop[(i + count - 1) % count], p = loop[i], after = loop[(i + 1) % count];
            const XrVector3f along = normalize({after.x - before.x, 0, after.y - before.y});
            const XrVector3f side = cross({0, 1, 0}, along) * (width / 2);
            inner.push_back(transformPoint(toWorld, XrVector3f{p.x, 0, p.y} - side));
            outer.push_back(transformPoint(toWorld, XrVector3f{p.x, 0, p.y} + side));
        }
        for (size_t i = 0; i < count; ++i) {
            const size_t next = (i + 1) % count;
            addQuad(inner[i], outer[i], outer[next], inner[next], color, color);
        }
    }
}

void OverlayRenderer::addLine(XrVector3f from, XrVector3f to, XrVector3f eye, float width, Color color) {
    const XrVector3f side = normalize(cross(to - from, eye - from)) * (width / 2);
    addQuad(from - side, from + side, to + side, to - side, {0, 0, 0, 0}, color);
}

void OverlayRenderer::addRing(XrVector3f centre, XrVector3f eye, float radius, float thickness, float fraction, Color color) {
    const XrVector3f forward = normalize(eye - centre);
    const XrVector3f right = normalize(cross({0, 1, 0}, forward)), up = cross(forward, right);
    constexpr int kSegments = 48;
    const int count = int(std::lround(kSegments * std::clamp(fraction, 0.0f, 1.0f)));
    auto at = [&](int i, float r) {
        const float angle = 2 * float(M_PI) * i / kSegments;
        return centre + right * (std::sin(angle) * r) + up * (std::cos(angle) * r);
    };
    for (int i = 0; i < count; ++i)
        addQuad(at(i, radius), at(i + 1, radius), at(i + 1, radius - thickness), at(i, radius - thickness), color, color);
}

void OverlayRenderer::draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection) {
    if (m_shapes.empty()) return;
    memcpy(m_vertices[frame].mapped, m_shapes.data(), m_shapes.size() * sizeof(Vertex));
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(viewProjection), viewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices[frame].handle, &offset);
    vkCmdDraw(cmd, uint32_t(m_shapes.size()), 1, 0, 0);
}
