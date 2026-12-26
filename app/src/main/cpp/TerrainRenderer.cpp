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

// Matches the uniform block in terrain.frag.
struct Shading { float toSun[3], heightScale; };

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

Mat4 terrainToWorld(const XrPosef& pose, const Terrain& terrain) {
    Mat4 m;
    m.m[5] = 0; m.m[6] = -1;
    m.m[9] = 1; m.m[10] = 0;
    m.m[12] = -terrain.width() / 2;
    m.m[14] = terrain.depth() / 2;
    return fromPose(pose) * m;
}

TerrainRenderer::TerrainRenderer(const VulkanContext& vk, const std::vector<uint8_t>& diffuse, VkRenderPass renderPass,
                                 VkSampleCountFlagBits samples, VkDescriptorSetLayout depthLayout) : m_vk(vk) {
    loadDiffuse(diffuse);
    m_shading = vk.createMappedBuffer(sizeof(Shading), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    createDescriptors();
    createPipeline(renderPass, samples, depthLayout);
}

TerrainRenderer::~TerrainRenderer() {
    vkDestroyPipeline(m_vk.device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_pipelineLayout, nullptr);
    vkDestroyDescriptorPool(m_vk.device, m_descriptorPool, nullptr);
    vkDestroyDescriptorSetLayout(m_vk.device, m_setLayout, nullptr);
    vkDestroySampler(m_vk.device, m_mapSampler, nullptr);
    vkDestroySampler(m_vk.device, m_diffuseSampler, nullptr);
    m_vk.destroy(m_diffuse);
    m_vk.destroy(m_shading);
    destroyTerrain();
}

void TerrainRenderer::destroyTerrain() {
    m_vk.destroy(m_heightmap);
    m_vk.destroy(m_light);
    for (auto& b : m_staging) m_vk.destroy(b);
    m_vk.destroy(m_vertices);
    m_vk.destroy(m_indices);
}

void TerrainRenderer::setTerrain(const Terrain& terrain) {
    VK_CHECK(vkQueueWaitIdle(m_vk.queue));  // earlier frames may still be drawing the old one
    destroyTerrain();
    createGrid(terrain);
    createMaps(terrain);
    bindImage(0, m_mapSampler, m_heightmap.view);
    bindImage(3, m_mapSampler, m_light.view);
    const auto& sun = TerrainLighting::kToSun;
    *static_cast<Shading*>(m_shading.mapped) = {{sun[0], sun[1], sun[2]}, 1 / terrain.sizeScale()};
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

void TerrainRenderer::createMaps(const Terrain& t) {
    ImageDesc desc{VK_FORMAT_R32_SFLOAT, t.columns(), t.rows()};
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    m_heightmap = m_vk.createImage(desc);
    desc.format = VK_FORMAT_R8G8B8A8_UNORM;
    m_light = m_vk.createImage(desc);
    for (auto& b : m_staging) b = m_vk.createMappedBuffer(t.heights().size() * (sizeof(float) + sizeof(uint32_t)), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    m_vk.submitAndWait([&](VkCommandBuffer cmd) { upload(cmd, 0, t); });
}

void TerrainRenderer::upload(VkCommandBuffer cmd, uint32_t frame, const Terrain& t) {
    m_lighting.bake(t, m_lightTexels);
    auto* staging = static_cast<uint8_t*>(m_staging[frame].mapped);
    VkDeviceSize offset = 0;
    auto replace = [&](const Image& image, const void* texels, VkDeviceSize size) {
        memcpy(staging + offset, texels, size);
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        const VkPipelineStageFlags shaders = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        // The whole image is replaced, so its old contents can be discarded.
        barrier(cmd, image.handle, range, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                shaders, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        VkBufferImageCopy copy{};
        copy.bufferOffset = offset;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = {t.columns(), t.rows(), 1};
        vkCmdCopyBufferToImage(cmd, m_staging[frame].handle, image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        barrier(cmd, image.handle, range, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, shaders, VK_ACCESS_SHADER_READ_BIT);
        offset += size;
    };
    replace(m_heightmap, t.heights().data(), t.heights().size() * sizeof(float));
    replace(m_light, m_lightTexels.data(), m_lightTexels.size() * sizeof(uint32_t));
}

// terrainDiffuse.dds is an uncompressed RGBA8 texture array with no mips, so generate those here.
void TerrainRenderer::loadDiffuse(const std::vector<uint8_t>& file) {
    constexpr size_t kHeaderSize = 148;  // magic + DDS_HEADER + DDS_HEADER_DXT10
    constexpr uint32_t kDxgiR8G8B8A8Unorm = 28;
    const uint8_t* bytes = file.data();
    const size_t length = file.size();
    if (length < kHeaderSize) FATAL("terrainDiffuse.dds is unreadable");
    auto field = [&](size_t offset) { uint32_t v; memcpy(&v, bytes + offset, 4); return v; };
    const uint32_t height = field(12), width = field(16), fileMips = std::max(field(28), 1u), layers = field(140);
    const size_t size = size_t(width) * height * layers * 4;
    if (memcmp(bytes, "DDS ", 4) || memcmp(bytes + 84, "DX10", 4) || field(128) != kDxgiR8G8B8A8Unorm ||
        fileMips != 1 || layers != 4 || length < kHeaderSize + size)
        FATAL("terrainDiffuse.dds is not the expected RGBA8 array");

    Buffer staging = m_vk.createMappedBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    memcpy(staging.mapped, bytes + kHeaderSize, size);

    uint32_t mips = 1;
    while (std::max(width, height) >> mips) ++mips;
    ImageDesc desc{VK_FORMAT_R8G8B8A8_SRGB, width, height};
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
    VK_CHECK(vkCreateSampler(m_vk.device, &sampler, nullptr, &m_mapSampler));
    sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampler.addressModeU = sampler.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampler.maxLod = VK_LOD_CLAMP_NONE;
    sampler.anisotropyEnable = VK_TRUE;
    sampler.maxAnisotropy = 4;
    VK_CHECK(vkCreateSampler(m_vk.device, &sampler, nullptr, &m_diffuseSampler));

    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = std::size(bindings);
    layout.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(m_vk.device, &layout, nullptr, &m_setLayout));

    const VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3 * kFramesInFlight},
                                              {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = kFramesInFlight;
    pool.poolSizeCount = uint32_t(std::size(poolSizes));
    pool.pPoolSizes = poolSizes;
    VK_CHECK(vkCreateDescriptorPool(m_vk.device, &pool, nullptr, &m_descriptorPool));
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = m_descriptorPool;
    std::array<VkDescriptorSetLayout, kFramesInFlight> layouts;
    layouts.fill(m_setLayout);
    alloc.descriptorSetCount = kFramesInFlight;
    alloc.pSetLayouts = layouts.data();
    VK_CHECK(vkAllocateDescriptorSets(m_vk.device, &alloc, m_sets.data()));
    bindImage(1, m_diffuseSampler, m_diffuse.view);
    const VkDescriptorBufferInfo shading{m_shading.handle, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstBinding = 2;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    write.pBufferInfo = &shading;
    for (VkDescriptorSet set : m_sets) {
        write.dstSet = set;
        vkUpdateDescriptorSets(m_vk.device, 1, &write, 0, nullptr);
    }
}

void TerrainRenderer::createPipeline(VkRenderPass renderPass, VkSampleCountFlagBits samples, VkDescriptorSetLayout depthLayout) {
    // Two matrices fill the 128 bytes of push constants that every Vulkan device guarantees.
    const VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(Mat4) * 2};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    const VkDescriptorSetLayout sets[] = {m_setLayout, depthLayout};
    layout.setLayoutCount = std::size(sets);
    layout.pSetLayouts = sets;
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

void TerrainRenderer::draw(VkCommandBuffer cmd, uint32_t frame, const std::array<Mat4, 2>& modelViewProjection, VkDescriptorSet depth) const {
    const VkDescriptorSet sets[] = {m_sets[frame], depth};
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, std::size(sets), sets, 0, nullptr);
    vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(modelViewProjection), modelViewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices.handle, &offset);
    vkCmdBindIndexBuffer(cmd, m_indices.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, m_indexCount, 1, 0, 0, 0);
}
