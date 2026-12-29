#include "OverlayRenderer.h"
#include <algorithm>
#include <cstring>
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#elif defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "third_party/stb_truetype.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace {
const uint32_t kVertexShader[] = {
#include "overlay.vert.inc"
};
const uint32_t kFragmentShader[] = {
#include "overlay.frag.inc"
};

// The atlas stores distances to the edges of characters, which keeps text sharp at any size.
constexpr float kGlyphPixels = 48;
constexpr int kGlyphPadding = 6;
constexpr int kAtlasWidth = 1024, kAtlasHeight = 512;
constexpr float kPi = 3.14159265f;
}

OverlayRenderer::OverlayRenderer(const VulkanContext& vk, const std::vector<uint8_t>& font, VkRenderPass renderPass, VkSampleCountFlagBits samples) : m_vk(vk) {
    for (auto& b : m_vertices) b = vk.createMappedBuffer(kMaxVertices * sizeof(Vertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);

    loadFont(font);
    createDescriptors();

    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Mat4) * 2};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &m_setLayout;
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
                       {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(Vertex, color)},
                       {2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)}};
    desc.cullMode = VK_CULL_MODE_NONE;
    desc.blend = true;
    m_pipeline = vk.createPipeline(desc);
}

OverlayRenderer::~OverlayRenderer() {
    vkDestroyPipeline(m_vk.device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_layout, nullptr);
    vkDestroyDescriptorPool(m_vk.device, m_pool, nullptr);
    vkDestroyDescriptorSetLayout(m_vk.device, m_setLayout, nullptr);
    vkDestroySampler(m_vk.device, m_sampler, nullptr);
    m_vk.destroy(m_atlas);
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

void OverlayRenderer::loadFont(const std::vector<uint8_t>& font) {
    stbtt_fontinfo info;
    if (font.empty() || !stbtt_InitFont(&info, font.data(), stbtt_GetFontOffsetForIndex(font.data(), 0))) FATAL("The font is unreadable");
    std::vector<uint32_t> characters;
    for (uint32_t c = 32; c < 127; ++c) characters.push_back(c);
    for (uint32_t c : {0xB0u, 0xB1u, 0xD7u}) characters.push_back(c);  // degree, plus-minus, times

    std::vector<uint8_t> pixels(kAtlasWidth * kAtlasHeight);
    const float scale = stbtt_ScaleForMappingEmToPixels(&info, kGlyphPixels);
    int x = 0, y = 0, rowHeight = 0;
    for (uint32_t c : characters) {
        int advance = 0, bearing = 0, w = 0, h = 0, left = 0, top = 0;
        stbtt_GetCodepointHMetrics(&info, int(c), &advance, &bearing);
        Glyph glyph;
        glyph.advance = advance * scale / kGlyphPixels;
        if (uint8_t* bitmap = stbtt_GetCodepointSDF(&info, scale, int(c), kGlyphPadding, 128, 128.0f / kGlyphPadding, &w, &h, &left, &top)) {
            if (x + w > kAtlasWidth) { x = 0; y += rowHeight + 1; rowHeight = 0; }
            if (y + h > kAtlasHeight) FATAL("The font doesn't fit its atlas");
            for (int row = 0; row < h; ++row) memcpy(&pixels[size_t(y + row) * kAtlasWidth + x], bitmap + row * w, w);
            stbtt_FreeSDF(bitmap, nullptr);
            glyph.uvLow = {float(x) / kAtlasWidth, float(y) / kAtlasHeight};
            glyph.uvHigh = {float(x + w) / kAtlasWidth, float(y + h) / kAtlasHeight};
            glyph.low = {left / kGlyphPixels, -top / kGlyphPixels};  // y is up here
            glyph.high = {(left + w) / kGlyphPixels, -(top + h) / kGlyphPixels};
            x += w + 1;
            rowHeight = std::max(rowHeight, h);
        }
        m_glyphs[c] = glyph;
    }

    ImageDesc desc{VK_FORMAT_R8_UNORM, kAtlasWidth, kAtlasHeight};
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    m_atlas = m_vk.createImage(desc);
    Buffer staging = m_vk.createMappedBuffer(pixels.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    memcpy(staging.mapped, pixels.data(), pixels.size());
    m_vk.submitAndWait([&](VkCommandBuffer cmd) {
        VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image = m_atlas.handle;
        barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {kAtlasWidth, kAtlasHeight, 1};
        vkCmdCopyBufferToImage(cmd, staging.handle, m_atlas.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    });
    m_vk.destroy(staging);
}

void OverlayRenderer::createDescriptors() {
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(m_vk.device, &sampler, nullptr, &m_sampler));
    const VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = 1;
    layout.pBindings = &binding;
    VK_CHECK(vkCreateDescriptorSetLayout(m_vk.device, &layout, nullptr, &m_setLayout));
    const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = 1;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    VK_CHECK(vkCreateDescriptorPool(m_vk.device, &pool, nullptr, &m_pool));
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = m_pool;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &m_setLayout;
    VK_CHECK(vkAllocateDescriptorSets(m_vk.device, &alloc, &m_set));
    const VkDescriptorImageInfo image{m_sampler, m_atlas.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = m_set;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    vkUpdateDescriptorSets(m_vk.device, 1, &write, 0, nullptr);
}

void OverlayRenderer::addPanel(const XrPosef& pose, XrVector2f centre, float width, float height, float corner, Color color) {
    const Mat4 toWorld = fromPose(pose);
    const XrVector3f middle = transformPoint(toWorld, {centre.x, centre.y, 0});
    constexpr int kSteps = 6;  // for each corner
    XrVector3f first{}, previous{};
    for (int i = 0; i < 4 * (kSteps + 1); ++i) {
        const int quarter = i / (kSteps + 1);
        const float angle = kPi / 2 * (quarter + float(i % (kSteps + 1)) / kSteps);
        const float x = (width / 2 - corner) * (quarter == 0 || quarter == 3 ? 1 : -1) + corner * std::cos(angle);
        const float y = (height / 2 - corner) * (quarter < 2 ? 1 : -1) + corner * std::sin(angle);
        const XrVector3f p = transformPoint(toWorld, {centre.x + x, centre.y + y, 0});
        if (i == 0) first = p;
        else addTriangle(middle, previous, p, color);
        previous = p;
    }
    addTriangle(middle, previous, first, color);
}

void OverlayRenderer::addArrow(const XrPosef& pose, XrVector2f centre, float size, bool up, Color color) {
    const float x = size / 2, y = up ? size / 4 : -size / 4;
    addTriangle(transform(pose, {centre.x - x, centre.y - y, 0}), transform(pose, {centre.x + x, centre.y - y, 0}), transform(pose, {centre.x, centre.y + y, 0}), color);
}

void OverlayRenderer::addTriangle(XrVector3f a, XrVector3f b, XrVector3f c, Color color) {
    if (m_shapes.size() + 3 > kMaxVertices) return;
    m_shapes.insert(m_shapes.end(), {{a, color}, {b, color}, {c, color}});
}

template <typename F>
void OverlayRenderer::forEachGlyph(const std::string& text, F&& f) const {
    for (size_t i = 0; i < text.size();) {
        const auto lead = uint8_t(text[i++]);
        uint32_t c = lead < 0x80 ? lead : lead < 0xE0 ? lead & 0x1F : lead & 0x0F;
        while (i < text.size() && (uint8_t(text[i]) & 0xC0) == 0x80) c = c << 6 | (uint8_t(text[i++]) & 0x3F);
        const auto found = m_glyphs.find(c);
        if (found != m_glyphs.end()) f(found->second);
    }
}

float OverlayRenderer::textWidth(const std::string& text, float size) const {
    float width = 0;
    forEachGlyph(text, [&](const Glyph& g) { width += g.advance * size; });
    return width;
}

void OverlayRenderer::addText(const XrPosef& pose, XrVector2f origin, float size, float align, const std::string& text, Color color) {
    const Mat4 toWorld = fromPose(pose);
    float pen = origin.x - align * textWidth(text, size);
    forEachGlyph(text, [&](const Glyph& g) {
        if (g.uvHigh.x > g.uvLow.x && m_shapes.size() + 6 <= kMaxVertices) {
            auto at = [&](bool right, bool bottom) {
                const XrVector3f p{pen + (right ? g.high.x : g.low.x) * size, origin.y + (bottom ? g.high.y : g.low.y) * size, 0};
                return Vertex{transformPoint(toWorld, p), color, {right ? g.uvHigh.x : g.uvLow.x, bottom ? g.uvHigh.y : g.uvLow.y}};
            };
            const Vertex a = at(false, false), b = at(true, false), c = at(true, true), d = at(false, true);
            m_shapes.insert(m_shapes.end(), {a, b, c, a, c, d});
        }
        pen += g.advance * size;
    });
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
        const float angle = 2 * kPi * i / kSegments;
        return centre + right * (std::sin(angle) * r) + up * (std::cos(angle) * r);
    };
    for (int i = 0; i < count; ++i)
        addQuad(at(i, radius), at(i + 1, radius), at(i + 1, radius - thickness), at(i, radius - thickness), color, color);
}

uint32_t OverlayRenderer::draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& viewProjection) {
    if (m_shapes.empty()) return 0;
    memcpy(m_vertices[frame].mapped, m_shapes.data(), m_shapes.size() * sizeof(Vertex));
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_layout, 0, 1, &m_set, 0, nullptr);
    vkCmdPushConstants(cmd, m_layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(viewProjection), viewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices[frame].handle, &offset);
    vkCmdDraw(cmd, uint32_t(m_shapes.size()), 1, 0, 0);
    return uint32_t(m_shapes.size() / 3);
}
