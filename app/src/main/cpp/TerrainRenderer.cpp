#include "TerrainRenderer.h"
#include <algorithm>
#include <cstring>
#include <vector>

namespace {
const uint32_t kVertexShader[] = {
#include "terrain.vert.inc"
};
const uint32_t kFragmentShader[] = {
#include "terrain.frag.inc"
};

struct Vertex { float x, y, u, v; };

void barrier(VkCommandBuffer cmd, VkImage image, VkImageSubresourceRange range, VkImageLayout from, VkImageLayout to,
             VkPipelineStageFlags srcStage, VkAccessFlags srcAccess, VkPipelineStageFlags dstStage, VkAccessFlags dstAccess) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = range;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

}

namespace {
constexpr uint32_t kMaxDepthResolution = 320;

constexpr size_t kDepthSlotFloats = 2 * kMaxDepthResolution * kMaxDepthResolution;
constexpr double kDepthFade = 0.1;     // seconds for a new image to take effect, about the time between them
constexpr double kDepthLifetime = 1.0;
constexpr float kLeaveOutInFront = 0.2f;  // metres

// Matches the buffer in terrain.vert.
struct DepthHeader {
    struct View { Mat4 toCamera, fromCamera; float tangents[4]; } views[12];
    float weights[6];
    int32_t slots[6];
    float width, depth;
    int32_t resolution, padding;
};
static_assert(sizeof(DepthHeader) == 12 * 144 + 64);
}

TerrainRenderer::TerrainRenderer(const VulkanContext& vk, AAssetManager* assets, VkRenderPass renderPass,
                                 VkSampleCountFlagBits samples) : m_vk(vk) {
    loadDiffuse(assets);
    for (auto& b : m_depthHeaders) {
        b = vk.createMappedBuffer(sizeof(DepthHeader), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        memset(b.mapped, 0, sizeof(DepthHeader));
    }
    m_depths = vk.createMappedBuffer(kDepthSlots * kDepthSlotFloats * sizeof(float), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
    createDescriptors();
    createPipeline(renderPass, samples);
}

TerrainRenderer::~TerrainRenderer() {
    vkDestroyPipeline(m_vk.device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_pipelineLayout, nullptr);
    vkDestroyDescriptorPool(m_vk.device, m_descriptorPool, nullptr);
    vkDestroyDescriptorSetLayout(m_vk.device, m_setLayout, nullptr);
    vkDestroySampler(m_vk.device, m_heightSampler, nullptr);
    vkDestroySampler(m_vk.device, m_diffuseSampler, nullptr);
    m_vk.destroy(m_diffuse);
    for (auto& b : m_depthHeaders) m_vk.destroy(b);
    m_vk.destroy(m_depths);
    destroyTerrain();
}

void TerrainRenderer::destroyTerrain() {
    m_vk.destroy(m_heightmap);
    for (auto& b : m_staging) m_vk.destroy(b);
    m_vk.destroy(m_vertices);
    m_vk.destroy(m_indices);
}

void TerrainRenderer::setTerrain(const Terrain& terrain) {
    VK_CHECK(vkQueueWaitIdle(m_vk.queue));  // earlier frames may still be drawing the old one
    destroyTerrain();
    createGrid(terrain);
    createHeightmap(terrain);
    bindImage(0, m_heightSampler, m_heightmap.view);
}

void TerrainRenderer::bindImage(uint32_t binding, VkSampler sampler, VkImageView view) const {
    const VkDescriptorImageInfo image{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstBinding = binding;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo = &image;
    for (VkDescriptorSet set : m_sets) {
        write.dstSet = set;
        vkUpdateDescriptorSets(m_vk.device, 1, &write, 0, nullptr);
    }
}

void TerrainRenderer::createGrid(const Terrain& t) {
    const uint32_t w = t.columns(), h = t.rows();
    m_vertices = m_vk.createMappedBuffer(sizeof(Vertex) * w * h, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
    auto* v = static_cast<Vertex*>(m_vertices.mapped);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)  // UVs address texel centres, so each vertex reads exactly its own height
            *v++ = {t.width() * x / (w - 1), t.depth() * y / (h - 1), (x + 0.5f) / w, (y + 0.5f) / h};

    // 32-bit indices: the original's 16-bit ones overflowed on surfaces over about 2.5 m square.
    m_indexCount = 6 * (w - 1) * (h - 1);
    m_indices = m_vk.createMappedBuffer(sizeof(uint32_t) * m_indexCount, VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
    auto* out = static_cast<uint32_t*>(m_indices.mapped);
    for (uint32_t y = 0; y + 1 < h; ++y)
        for (uint32_t x = 0; x + 1 < w; ++x) {
            const uint32_t i = x + y * w;
            for (uint32_t index : {i, i + w + 1, i + w, i, i + 1, i + w + 1}) *out++ = index;
        }
}

void TerrainRenderer::createHeightmap(const Terrain& t) {
    ImageDesc desc{VK_FORMAT_R32_SFLOAT, t.columns(), t.rows()};
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    m_heightmap = m_vk.createImage(desc);
    for (auto& b : m_staging) b = m_vk.createMappedBuffer(t.heights().size() * sizeof(float), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    m_vk.submitAndWait([&](VkCommandBuffer cmd) { upload(cmd, 0, t); });
}

void TerrainRenderer::upload(VkCommandBuffer cmd, uint32_t frame, const Terrain& t) {
    memcpy(m_staging[frame].mapped, t.heights().data(), t.heights().size() * sizeof(float));
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    const VkPipelineStageFlags shaders = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    // The whole image is replaced, so its old contents can be discarded.
    barrier(cmd, m_heightmap.handle, range, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            shaders, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {t.columns(), t.rows(), 1};
    vkCmdCopyBufferToImage(cmd, m_staging[frame].handle, m_heightmap.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
    barrier(cmd, m_heightmap.handle, range, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, shaders, VK_ACCESS_SHADER_READ_BIT);
}

// terrainDiffuse.dds is an uncompressed RGBA8 texture array with no mips, so generate those here.
void TerrainRenderer::loadDiffuse(AAssetManager* assets) {
    constexpr size_t kHeaderSize = 148;  // magic + DDS_HEADER + DDS_HEADER_DXT10
    constexpr uint32_t kDxgiR8G8B8A8Unorm = 28;
    AAsset* asset = AAssetManager_open(assets, "terrainDiffuse.dds", AASSET_MODE_BUFFER);
    if (!asset) FATAL("terrainDiffuse.dds is missing");
    const auto* bytes = static_cast<const uint8_t*>(AAsset_getBuffer(asset));
    const size_t length = AAsset_getLength(asset);
    if (!bytes || length < kHeaderSize) FATAL("terrainDiffuse.dds is unreadable");
    auto field = [&](size_t offset) { uint32_t v; memcpy(&v, bytes + offset, 4); return v; };
    const uint32_t height = field(12), width = field(16), fileMips = std::max(field(28), 1u), layers = field(140);
    const size_t size = size_t(width) * height * layers * 4;
    if (memcmp(bytes, "DDS ", 4) || memcmp(bytes + 84, "DX10", 4) || field(128) != kDxgiR8G8B8A8Unorm ||
        fileMips != 1 || layers != 4 || length < kHeaderSize + size)
        FATAL("terrainDiffuse.dds is not the expected RGBA8 array");

    Buffer staging = m_vk.createMappedBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    memcpy(staging.mapped, bytes + kHeaderSize, size);
    AAsset_close(asset);

    uint32_t mips = 1;
    while (std::max(width, height) >> mips) ++mips;
    ImageDesc desc{VK_FORMAT_R8G8B8A8_UNORM, width, height};
    desc.layers = layers;
    desc.mips = mips;
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    desc.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    m_diffuse = m_vk.createImage(desc);

    m_vk.submitAndWait([&](VkCommandBuffer cmd) {
        const VkPipelineStageFlags transfer = VK_PIPELINE_STAGE_TRANSFER_BIT;
        auto mipRange = [&](uint32_t first, uint32_t count) { return VkImageSubresourceRange{VK_IMAGE_ASPECT_COLOR_BIT, first, count, 0, layers}; };
        barrier(cmd, m_diffuse.handle, mipRange(0, mips), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, transfer, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers};
        copy.imageExtent = {width, height, 1};
        vkCmdCopyBufferToImage(cmd, staging.handle, m_diffuse.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        for (uint32_t mip = 1; mip < mips; ++mip) {
            barrier(cmd, m_diffuse.handle, mipRange(mip - 1, 1), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    transfer, VK_ACCESS_TRANSFER_WRITE_BIT, transfer, VK_ACCESS_TRANSFER_READ_BIT);
            auto extent = [&](uint32_t m) { return VkOffset3D{int32_t(std::max(width >> m, 1u)), int32_t(std::max(height >> m, 1u)), 1}; };
            VkImageBlit blit{};
            blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip - 1, 0, layers};
            blit.srcOffsets[1] = extent(mip - 1);
            blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, layers};
            blit.dstOffsets[1] = extent(mip);
            vkCmdBlitImage(cmd, m_diffuse.handle, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m_diffuse.handle,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        }
        barrier(cmd, m_diffuse.handle, mipRange(0, mips - 1), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                transfer, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        barrier(cmd, m_diffuse.handle, mipRange(mips - 1, 1), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                transfer, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    });
    m_vk.destroy(staging);
}

void TerrainRenderer::createDescriptors() {
    VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampler.magFilter = sampler.minFilter = VK_FILTER_LINEAR;
    sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VK_CHECK(vkCreateSampler(m_vk.device, &sampler, nullptr, &m_heightSampler));
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU = sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.maxLod = VK_LOD_CLAMP_NONE;
    sampler.anisotropyEnable = VK_TRUE;
    sampler.maxAnisotropy = 4;
    VK_CHECK(vkCreateSampler(m_vk.device, &sampler, nullptr, &m_diffuseSampler));

    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = std::size(bindings);
    layout.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(m_vk.device, &layout, nullptr, &m_setLayout));

    const VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kFramesInFlight},
                                              {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * kFramesInFlight}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = kFramesInFlight;
    pool.poolSizeCount = std::size(poolSizes);
    pool.pPoolSizes = poolSizes;
    VK_CHECK(vkCreateDescriptorPool(m_vk.device, &pool, nullptr, &m_descriptorPool));
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = m_descriptorPool;
    std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
    layouts.fill(m_setLayout);
    alloc.descriptorSetCount = kFramesInFlight;
    alloc.pSetLayouts = layouts.data();
    VK_CHECK(vkAllocateDescriptorSets(m_vk.device, &alloc, m_sets.data()));
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        const VkDescriptorBufferInfo buffers[] = {{m_depthHeaders[i].handle, 0, VK_WHOLE_SIZE}, {m_depths.handle, 0, VK_WHOLE_SIZE}};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = m_sets[i];
        write.dstBinding = 2;
        write.descriptorCount = 2;  // continues into binding 3
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = buffers;
        vkUpdateDescriptorSets(m_vk.device, 1, &write, 0, nullptr);
    }

    bindImage(1, m_diffuseSampler, m_diffuse.view);
}

void TerrainRenderer::createPipeline(VkRenderPass renderPass, VkSampleCountFlagBits samples) {
    // Two matrices fill the 128 bytes of push constants that every Vulkan device guarantees.
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Mat4) * 2};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &m_setLayout;
    layout.pushConstantRangeCount = 1;
    layout.pPushConstantRanges = &push;
    VK_CHECK(vkCreatePipelineLayout(m_vk.device, &layout, nullptr, &m_pipelineLayout));

    PipelineDesc desc;
    desc.renderPass = renderPass;
    desc.layout = m_pipelineLayout;
    desc.samples = samples;
    desc.vertexShader = {kVertexShader, sizeof(kVertexShader)};
    desc.fragmentShader = {kFragmentShader, sizeof(kFragmentShader)};
    desc.vertexStride = sizeof(Vertex);
    desc.attributes = {{0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, x)}, {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, u)}};
    m_pipeline = m_vk.createPipeline(desc);
}

// Replaces the marked depths in a row of an image with the nearest ones beside them.
static void fillGaps(const float* in, float* out, const uint8_t* marked, int size) {
    auto known = [&](int i) { return !marked[i] && in[i] > 0; };
    for (int i = 0; i < size;) {
        if (!marked[i]) { ++i; continue; }
        const int first = i;
        while (i < size && marked[i]) ++i;
        int l = first - 1, r = i;
        while (l >= 0 && !known(l)) --l;
        while (r < size && !known(r)) ++r;
        const float before = l >= 0 ? in[l] : 0, after = r < size ? in[r] : 0;
        const bool sameSurface = std::isfinite(before) && std::isfinite(after) && std::abs(before - after) < 0.1f * std::min(before, after);
        for (int k = first; k < i; ++k) {
            const float t = float(k - first + 1) / (i - first + 1);
            out[k] = before <= 0 ? after : after <= 0 ? before : sameSurface ? before + (after - before) * t : t < 0.5f ? before : after;
        }
    }
}

void TerrainRenderer::addDepthImage(const DepthSensor::Image& image, double time, const std::vector<DepthSensor::Ball>& leaveOut) {
    const uint32_t size = image.resolution;
    if (!image.depths || size > kMaxDepthResolution) return;
    if (!m_depthImages.empty() && m_depthImages.front().image.resolution != size) m_depthImages.clear();
    const uint32_t slot = m_nextDepthSlot;
    m_nextDepthSlot = (slot + 1) % kDepthSlots;
    float* out = static_cast<float*>(m_depths.mapped) + size_t(slot) * 2 * size * size;
    memcpy(out, image.depths, 2 * sizeof(float) * size * size);

    std::vector<uint8_t> marked(leaveOut.empty() ? 0 : size * size);
    for (int eye = 0; eye < 2 && !leaveOut.empty(); ++eye, out += size * size) {
        const float* in = image.depths + eye * size * size;
        std::fill(marked.begin(), marked.end(), 0);
        const Mat4 toCamera = rigidInverse(fromPose(image.poses[eye]));
        const XrFovf& fov = image.fovs[eye];
        const float left = std::tan(fov.angleLeft), top = std::tan(fov.angleUp);
        const float stepX = (std::tan(fov.angleRight) - left) / size, stepY = (std::tan(fov.angleDown) - top) / size;
        for (const auto& ball : leaveOut) {
            // Take a whole disc of the image, whatever its depth. One of the depth cameras can't see
            // a strip beside close objects, and the runtime makes up distances for it that lie
            // between the object and the background. Only things well in front of the ball stay.
            const XrVector3f c = transformPoint(toCamera, ball.centre);
            const float distance = -c.z;
            if (distance < 0.05f) continue;
            const float x = (c.x / distance - left) / stepX - 0.5f, y = (c.y / distance - top) / stepY - 0.5f;
            const float radius = ball.radius / distance / stepX;
            const int y0 = std::max(0, int(std::ceil(y - radius))), y1 = std::min(int(size) - 1, int(std::floor(y + radius)));
            for (int row = y0; row <= y1; ++row) {
                const float half = std::sqrt(std::max(0.0f, radius * radius - (row - y) * (row - y)));
                const int x0 = std::max(0, int(std::ceil(x - half))), x1 = std::min(int(size) - 1, int(std::floor(x + half)));
                for (int column = x0; column <= x1; ++column) {
                    const float d = in[row * size + column];
                    if (d <= 0 || d > distance - kLeaveOutInFront) marked[row * size + column] = 1;
                }
            }
        }
        for (uint32_t row = 0; row < size; ++row) fillGaps(in + row * size, out + row * size, marked.data() + row * size, int(size));
    }
    m_depthImages.push_front({image, time, slot});
    m_depthImages.front().image.depths = nullptr;  // only valid until the next one is acquired
    if (m_depthImages.size() > kDepthImages) m_depthImages.pop_back();
}

bool TerrainRenderer::setDepthImages(uint32_t frame, double time, const Mat4& terrainToWorld, const Terrain& terrain) {
    while (!m_depthImages.empty() && time - m_depthImages.back().added > kDepthLifetime) m_depthImages.pop_back();
    DepthHeader header{};
    const Mat4 worldToTerrain = rigidInverse(terrainToWorld);
    // The newest image fades in while the oldest fades out, so that nothing jumps.
    const float fade = m_depthImages.empty() ? 0 : float(std::min(1.0, (time - m_depthImages.front().added) / kDepthFade));
    for (size_t i = 0; i < m_depthImages.size(); ++i) {
        const DepthImage& d = m_depthImages[i];
        header.weights[i] = m_depthImages.size() == 1 ? 1 : i == 0 ? fade : i == kDepthImages - 1 ? 1 - fade : 1;
        header.slots[i] = int32_t(d.slot);
        header.resolution = int32_t(d.image.resolution);
        for (int eye = 0; eye < 2; ++eye) {
            DepthHeader::View& view = header.views[2 * i + eye];
            view.fromCamera = worldToTerrain * fromPose(d.image.poses[eye]);
            view.toCamera = rigidInverse(view.fromCamera);
            const XrFovf& fov = d.image.fovs[eye];
            const float angles[] = {fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown};
            for (int k = 0; k < 4; ++k) view.tangents[k] = std::tan(angles[k]);
        }
    }
    header.width = terrain.width();
    header.depth = terrain.depth();
    memcpy(m_depthHeaders[frame].mapped, &header, sizeof(header));
    return !m_depthImages.empty();
}

void TerrainRenderer::draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& modelViewProjection) const {
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, 1, &m_sets[frame], 0, nullptr);
    vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(modelViewProjection), modelViewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices.handle, &offset);
    vkCmdBindIndexBuffer(cmd, m_indices.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, m_indexCount, 1, 0, 0, 0);
}
