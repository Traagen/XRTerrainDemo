#pragma once
#include "Surface.h"
#include "TerrainRenderer.h"
#include "VulkanContext.h"
#include "XrMath.h"
#include <vector>

struct Color { float r, g, b, a; };

// Draws translucent, unlit shapes rebuilt every frame: surface outlines, pointers and reticles.
// All positions are in world space.
class OverlayRenderer {
public:
    OverlayRenderer(const VulkanContext& vk, VkRenderPass renderPass, VkSampleCountFlagBits samples);
    ~OverlayRenderer();
    OverlayRenderer(const OverlayRenderer&) = delete;
    OverlayRenderer& operator=(const OverlayRenderer&) = delete;

    void clear() { m_shapes.clear(); }
    // A flat rectangle in the pose's xz plane, with a border inside its edge.
    void addRectangle(const XrPosef& pose, float width, float depth, float border, Color fill, Color edge);
    // The outline of a surface.
    void addOutline(const Surface& surface, float width, Color color);
    // A line of constant width, turned to face the eye. It fades in from its start.
    void addLine(XrVector3f from, XrVector3f to, XrVector3f eye, float width, Color color);
    // A ring facing the eye, drawn clockwise from the top for the given fraction of a turn.
    void addRing(XrVector3f centre, XrVector3f eye, float radius, float thickness, float fraction, Color color);

    void draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection);

private:
    struct Vertex { XrVector3f position; Color color; };
    static constexpr size_t kMaxVertices = 16384;
    void addQuad(XrVector3f a, XrVector3f b, XrVector3f c, XrVector3f d, Color ab, Color cd);

    const VulkanContext& m_vk;
    std::vector<Vertex> m_shapes;
    std::array<Buffer, kFramesInFlight> m_vertices;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};
