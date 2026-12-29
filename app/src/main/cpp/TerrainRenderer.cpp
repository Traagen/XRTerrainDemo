#include "TerrainRenderer.h"
#include <algorithm>
#include <cmath>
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
struct Shading {
    float eyes[2][4];
    float toSun[3], heightScale;
    float wind[2], sandy;
};

// The point that a view projection matrix looks from: the only one with x, y and w all 0.
void findEye(const Mat4& matrix, float eye[4]) {
    double rows[3][4];
    constexpr int kRows[] = {0, 1, 3};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) rows[r][c] = matrix.m[c * 4 + kRows[r]];
    auto determinant = [&](int a, int b, int c) {
        return rows[0][a] * (rows[1][b] * rows[2][c] - rows[1][c] * rows[2][b]) - rows[0][b] * (rows[1][a] * rows[2][c] - rows[1][c] * rows[2][a]) +
               rows[0][c] * (rows[1][a] * rows[2][b] - rows[1][b] * rows[2][a]);
    };
    const double whole = determinant(0, 1, 2);
    eye[0] = float(-determinant(3, 1, 2) / whole);
    eye[1] = float(-determinant(0, 3, 2) / whole);
    eye[2] = float(-determinant(0, 1, 3) / whole);
    eye[3] = 1;
}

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

TerrainRenderer::TerrainRenderer(const VulkanContext& vk, const std::vector<uint8_t>& materialColor, const std::vector<uint8_t>& materialSurface,
                                 VkRenderPass renderPass, VkSampleCountFlagBits samples, VkDescriptorSetLayout depthLayout) : m_vk(vk) {
    m_materialColor = loadMaterials(materialColor);
    m_materialSurface = loadMaterials(materialSurface);
    for (auto& b : m_shading) b = vk.createMappedBuffer(sizeof(Shading), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
    createDescriptors();
    createPipeline(renderPass, samples, depthLayout);
}

TerrainRenderer::~TerrainRenderer() {
    vkDestroyPipeline(m_vk.device, m_pipeline, nullptr);
    vkDestroyPipelineLayout(m_vk.device, m_pipelineLayout, nullptr);
    vkDestroyDescriptorPool(m_vk.device, m_descriptorPool, nullptr);
    vkDestroyDescriptorSetLayout(m_vk.device, m_setLayout, nullptr);
    vkDestroySampler(m_vk.device, m_mapSampler, nullptr);
    vkDestroySampler(m_vk.device, m_materialSampler, nullptr);
    m_vk.destroy(m_materialColor);
    m_vk.destroy(m_materialSurface);
    for (auto& b : m_shading) m_vk.destroy(b);
    destroyTerrain();
}

void TerrainRenderer::destroyTerrain() {
    m_vk.destroy(m_heightmap);
    m_vk.destroy(m_light);
    m_vk.destroy(m_ground);
    m_vk.destroy(m_ice);
    m_vk.destroy(m_landmarks);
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
    bindImage(5, m_mapSampler, m_ground.view);
    bindImage(6, m_mapSampler, m_ice.view);
    bindImage(7, m_mapSampler, m_landmarks.view);
    m_heightScale = 1 / terrain.sizeScale();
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
    // In narrow strips, so that the GPU still remembers most corners from the row before.
    constexpr uint32_t kStrip = 6;
    for (uint32_t left = 0; left + 1 < w; left += kStrip)
        for (uint32_t y = 0; y + 1 < h; ++y)
            for (uint32_t x = left; x < std::min(left + kStrip, w - 1); ++x) {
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
    m_ground = m_vk.createImage(desc);
    m_ice = m_vk.createImage(desc);
    m_landmarks = m_vk.createImage(desc);
    for (auto& b : m_staging) b = m_vk.createMappedBuffer(t.heights().size() * (sizeof(float) + 4 * sizeof(uint32_t)), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    m_vk.submitAndWait([&](VkCommandBuffer cmd) { upload(cmd, 0, t); });
}

void TerrainRenderer::upload(VkCommandBuffer cmd, uint32_t frame, const Terrain& t) {
    const float direction = t.windDirection() * 3.14159265f / 180;
    m_wind[0] = std::cos(direction);
    m_wind[1] = std::sin(direction);
    m_sandy = t.sandy() ? 1.0f : 0.0f;
    m_lighting.bake(t, m_lightTexels);
    t.describeGround(m_groundTexels);
    t.describeIce(m_iceTexels);
    t.describeLandmarks(m_landmarkTexels);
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
    replace(m_ground, m_groundTexels.data(), m_groundTexels.size() * sizeof(uint32_t));
    replace(m_ice, m_iceTexels.data(), m_iceTexels.size() * sizeof(uint32_t));
    replace(m_landmarks, m_landmarkTexels.data(), m_landmarkTexels.size() * sizeof(uint32_t));
}

// Copies a compressed texture array to the GPU. tools/pack_materials.py describes the format.
Image TerrainRenderer::loadMaterials(const std::vector<uint8_t>& file) const {
    struct { char name[4]; uint32_t format, width, height, layers, mips; } header;
    if (file.size() < sizeof(header)) FATAL("A material file is unreadable");
    memcpy(&header, file.data(), sizeof(header));
    if (memcmp(header.name, "TXAR", 4) || header.mips == 0 || header.mips > 16) FATAL("A material file has an unexpected format");
    const auto format = VkFormat(header.format);
    VkFormatProperties properties;
    vkGetPhysicalDeviceFormatProperties(m_vk.physicalDevice, format, &properties);
    if (!(properties.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) FATAL("This GPU can't read texture format %u", header.format);

    const bool astc = format == VK_FORMAT_ASTC_6x6_UNORM_BLOCK || format == VK_FORMAT_ASTC_6x6_SRGB_BLOCK;
    if (!astc && format != VK_FORMAT_BC7_UNORM_BLOCK && format != VK_FORMAT_BC7_SRGB_BLOCK) FATAL("Unknown texture format %u", header.format);
    const uint32_t block = astc ? 6 : 4;
    std::vector<VkBufferImageCopy> copies(header.mips);
    VkDeviceSize size = 0;
    for (uint32_t mip = 0; mip < header.mips; ++mip) {
        const uint32_t width = std::max(header.width >> mip, 1u), height = std::max(header.height >> mip, 1u);
        copies[mip].bufferOffset = size;
        copies[mip].imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, 0, header.layers};
        copies[mip].imageExtent = {width, height, 1};
        size += VkDeviceSize((width + block - 1) / block) * ((height + block - 1) / block) * 16 * header.layers;
    }
    if (file.size() != sizeof(header) + size) FATAL("A material file has the wrong length");
    Buffer staging = m_vk.createMappedBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
    memcpy(staging.mapped, file.data() + sizeof(header), size_t(size));

    ImageDesc desc{format, header.width, header.height};
    desc.layers = header.layers;
    desc.mips = header.mips;
    desc.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    desc.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    const Image image = m_vk.createImage(desc);
    m_vk.submitAndWait([&](VkCommandBuffer cmd) {
        const VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, header.mips, 0, header.layers};
        barrier(cmd, image.handle, all, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
        vkCmdCopyBufferToImage(cmd, staging.handle, image.handle, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(copies.size()), copies.data());
        barrier(cmd, image.handle, all, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    });
    m_vk.destroy(staging);
    return image;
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
    VK_CHECK(vkCreateSampler(m_vk.device, &sampler, nullptr, &m_materialSampler));

    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = std::size(bindings);
    layout.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(m_vk.device, &layout, nullptr, &m_setLayout));

    const VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 7 * kFramesInFlight},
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
    bindImage(1, m_materialSampler, m_materialColor.view);
    bindImage(4, m_materialSampler, m_materialSurface.view);
    for (uint32_t i = 0; i < kFramesInFlight; ++i) {
        const VkDescriptorBufferInfo shading{m_shading[i].handle, 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = m_sets[i];
        write.dstBinding = 2;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.pBufferInfo = &shading;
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
    auto& shading = *static_cast<Shading*>(m_shading[frame].mapped);
    for (int i = 0; i < 2; ++i) findEye(modelViewProjection[i], shading.eyes[i]);
    std::copy_n(TerrainLighting::kToSun, 3, shading.toSun);
    shading.heightScale = m_heightScale;
    std::copy_n(m_wind, 2, shading.wind);
    shading.sandy = m_sandy;
    const VkDescriptorSet sets[] = {m_sets[frame], depth};
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, std::size(sets), sets, 0, nullptr);
    vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(modelViewProjection), modelViewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices.handle, &offset);
    vkCmdBindIndexBuffer(cmd, m_indices.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, m_indexCount, 1, 0, 0, 0);
}
