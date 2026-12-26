#pragma once
#include "Surface.h"
#include "TerrainRenderer.h"
#include "VulkanContext.h"
#include "XrMath.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct Color { float r, g, b, a; };

// Draws translucent, unlit shapes and text rebuilt every frame: outlines, pointers and panels.
// All positions are in world space.
class OverlayRenderer {
public:
    // Takes the contents of a TrueType font file.
    OverlayRenderer(const VulkanContext& vk, const std::vector<uint8_t>& font, VkRenderPass renderPass, VkSampleCountFlagBits samples);
    ~OverlayRenderer();
    OverlayRenderer(const OverlayRenderer&) = delete;
    OverlayRenderer& operator=(const OverlayRenderer&) = delete;

    void clear() { m_shapes.clear(); }
    // A flat rectangle in the pose's xz plane, with a border inside its edge.
    void addRectangle(const XrPosef& pose, float width, float depth, float border, Color fill, Color edge);
    // A rectangle standing in the pose's xy plane, around a point in it, with rounded corners.
    void addPanel(const XrPosef& pose, XrVector2f centre, float width, float height, float corner, Color color);
    // UTF-8 text in the pose's xy plane, on one line. Size is the font's, in metres, and the
    // origin is on the baseline: at its left end, or its middle or right end for an align of 0.5 or 1.
    void addText(const XrPosef& pose, XrVector2f origin, float size, float align, const std::string& text, Color color);
    // A solid triangle in the pose's xy plane that points down, or up.
    void addArrow(const XrPosef& pose, XrVector2f centre, float size, bool up, Color color);
    float textWidth(const std::string& text, float size) const;
    // The outline of a surface.
    void addOutline(const Surface& surface, float width, Color color);
    // A line of constant width, turned to face the eye. It fades in from its start.
    void addLine(XrVector3f from, XrVector3f to, XrVector3f eye, float width, Color color);
    // A ring facing the eye, drawn clockwise from the top for the given fraction of a turn.
    void addRing(XrVector3f centre, XrVector3f eye, float radius, float thickness, float fraction, Color color);

    void draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection);

private:
    struct Vertex { XrVector3f position; Color color; XrVector2f uv{-1, -1}; };  // uv is negative without text
    static constexpr size_t kMaxVertices = 32768;
    void addTriangle(XrVector3f a, XrVector3f b, XrVector3f c, Color color);
    void addQuad(XrVector3f a, XrVector3f b, XrVector3f c, XrVector3f d, Color ab, Color cd);

    // Where a character is in the atlas, and relative to the pen for a font size of 1.
    struct Glyph { XrVector2f uvLow, uvHigh, low, high; float advance = 0; };
    void loadFont(const std::vector<uint8_t>& font);
    void createDescriptors();
    template <typename F> void forEachGlyph(const std::string& text, F&& f) const;

    const VulkanContext& m_vk;
    std::map<uint32_t, Glyph> m_glyphs;
    Image m_atlas;
    VkSampler m_sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
    VkDescriptorPool m_pool = VK_NULL_HANDLE;
    VkDescriptorSet m_set = VK_NULL_HANDLE;
    std::vector<Vertex> m_shapes;
    std::array<Buffer, kFramesInFlight> m_vertices;
    VkPipelineLayout m_layout = VK_NULL_HANDLE;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
};
