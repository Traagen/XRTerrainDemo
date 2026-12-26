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

VkShaderModule shaderModule(VkDevice device, const uint32_t* code, size_t bytes) {
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = bytes;
    info.pCode = code;
    VkShaderModule module;
    VK_CHECK(vkCreateShaderModule(device, &info, nullptr, &module));
    return module;
}
}

TerrainRenderer::TerrainRenderer(const VulkanContext& vk, AAssetManager* assets, VkRenderPass renderPass,
                                 VkSampleCountFlagBits samples, const Terrain& terrain) : m_vk(vk) {
    createGrid(terrain);
    createHeightmap(terrain);
    loadDiffuse(assets);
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
    m_vk.destroy(m_heightmap);
    m_vk.destroy(m_diffuse);
    for (auto& b : m_staging) m_vk.destroy(b);
    m_vk.destroy(m_vertices);
    m_vk.destroy(m_indices);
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
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = 2;
    layout.pBindings = bindings;
    VK_CHECK(vkCreateDescriptorSetLayout(m_vk.device, &layout, nullptr, &m_setLayout));

    const VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = 1;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &poolSize;
    VK_CHECK(vkCreateDescriptorPool(m_vk.device, &pool, nullptr, &m_descriptorPool));
    VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    alloc.descriptorPool = m_descriptorPool;
    alloc.descriptorSetCount = 1;
    alloc.pSetLayouts = &m_setLayout;
    VK_CHECK(vkAllocateDescriptorSets(m_vk.device, &alloc, &m_set));

    const VkDescriptorImageInfo images[] = {
        {m_heightSampler, m_heightmap.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {m_diffuseSampler, m_diffuse.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet writes[2];
    for (uint32_t i = 0; i < 2; ++i) {
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writes[i].dstSet = m_set;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &images[i];
    }
    vkUpdateDescriptorSets(m_vk.device, 2, writes, 0, nullptr);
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

    VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}, {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO}};
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = shaderModule(m_vk.device, kVertexShader, sizeof(kVertexShader));
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = shaderModule(m_vk.device, kFragmentShader, sizeof(kFragmentShader));
    stages[0].pName = stages[1].pName = "main";

    const VkVertexInputBindingDescription binding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription attributes[] = {
        {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, x)}, {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, u)}};
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 1;
    input.pVertexBindingDescriptions = &binding;
    input.vertexAttributeDescriptionCount = 2;
    input.pVertexAttributeDescriptions = attributes;
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.cullMode = VK_CULL_MODE_BACK_BIT;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = samples;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
    depth.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &attachment;
    const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;

    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = m_pipelineLayout;
    info.renderPass = renderPass;
    VK_CHECK(vkCreateGraphicsPipelines(m_vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &m_pipeline));
    for (auto& stage : stages) vkDestroyShaderModule(m_vk.device, stage.module, nullptr);
}

void TerrainRenderer::draw(VkCommandBuffer cmd, const std::array<Mat4, 2>& modelViewProjection) const {
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0, 1, &m_set, 0, nullptr);
    vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(modelViewProjection), modelViewProjection.data());
    vkCmdBindVertexBuffers(cmd, 0, 1, &m_vertices.handle, &offset);
    vkCmdBindIndexBuffer(cmd, m_indices.handle, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, m_indexCount, 1, 0, 0, 0);
}
