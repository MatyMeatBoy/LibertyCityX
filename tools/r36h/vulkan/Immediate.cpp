#include "Immediate.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

namespace re3::vulkan {
namespace {

constexpr uint32_t MaxVertices = 16384;
constexpr uint32_t MaxIndices = 32768;
constexpr VkDeviceSize IndexStart = MaxVertices * sizeof(ImmediateVertex);
constexpr VkDeviceSize UniformStart = IndexStart + MaxIndices * sizeof(uint16_t);
static_assert(sizeof(ImmediateVertex) == 28 && offsetof(ImmediateVertex, r) == 16);

struct alignas(16) ImmediateUniforms {
    float alpha[4], fog[4], fogColor[4];
    float projection[16], view[16], world[16];
    float ambient[4], lights[4][8][4], material[4], surface[4], transform[4];
};
static_assert(offsetof(ImmediateUniforms, transform) == 800 && sizeof(ImmediateUniforms) == 816);
constexpr VkDeviceSize SampleStart = UniformStart + sizeof(ImmediateUniforms);

bool Check(VkResult result, const char *operation)
{
    if (result == VK_SUCCESS)
        return true;
    std::fprintf(stderr, "%s failed (VkResult %d)\n", operation, int(result));
    return false;
}

VkShaderModule ReadShader(VkDevice device, const char *path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto bytes = file.tellg();
    if (bytes <= 0 || bytes % sizeof(uint32_t) || bytes > 1024 * 1024) {
        std::fprintf(stderr, "Invalid SPIR-V module: %s\n", path);
        return VK_NULL_HANDLE;
    }
    std::vector<uint32_t> code(size_t(bytes) / sizeof(uint32_t));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(code.data()), bytes) || code.front() != 0x07230203) {
        std::fprintf(stderr, "Cannot read SPIR-V module: %s\n", path);
        return VK_NULL_HANDLE;
    }
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = size_t(bytes);
    info.pCode = code.data();
    VkShaderModule module = VK_NULL_HANDLE;
    Check(vkCreateShaderModule(device, &info, nullptr, &module), "vkCreateShaderModule");
    return module;
}

} // namespace

Immediate::~Immediate()
{
    const auto device = panel.Device();
    if (!device)
        return;
    vkDeviceWaitIdle(device);
    if (pipeline)
        vkDestroyPipeline(device, pipeline, nullptr);
    if (layout)
        vkDestroyPipelineLayout(device, layout, nullptr);
    if (descriptorPool)
        vkDestroyDescriptorPool(device, descriptorPool, nullptr);
    if (descriptorLayout)
        vkDestroyDescriptorSetLayout(device, descriptorLayout, nullptr);
    for (const auto &texture : textures) {
        if (texture.sampler)
            vkDestroySampler(device, texture.sampler, nullptr);
        if (texture.view)
            vkDestroyImageView(device, texture.view, nullptr);
        if (texture.image)
            vkDestroyImage(device, texture.image, nullptr);
        if (texture.memory)
            vkFreeMemory(device, texture.memory, nullptr);
    }
    if (mapped)
        vkUnmapMemory(device, memory);
    if (buffer)
        vkDestroyBuffer(device, buffer, nullptr);
    if (memory)
        vkFreeMemory(device, memory, nullptr);
}

bool Immediate::Open(const char *vertexSpv, const char *fragmentSpv, bool depthTest,
                     const std::vector<ImmediateTexture> &sources, bool spatial, const float *matrices)
{
    constexpr uint8_t white[] = {255, 255, 255, 255};
    if (sources.size() > 64 || !CreateBuffers())
        return false;
    textures.resize(sources.empty() ? 1 : sources.size());
    for (size_t i = 0; i < textures.size(); ++i)
        if (!CreateTexture(textures[i], sources.empty() ? ImmediateTexture{white, {1, 1}, false} : sources[i]))
            return false;
    return CreateDescriptors(spatial, matrices) && CreatePipeline(vertexSpv, fragmentSpv, depthTest, spatial);
}

bool Immediate::CreateBuffers()
{
    const auto device = panel.Device();
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = SampleStart + 8;
    info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (!Check(vkCreateBuffer(device, &info, nullptr, &buffer), "immediate buffer"))
        return false;
    VkMemoryRequirements required{};
    vkGetBufferMemoryRequirements(device, buffer, &required);
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(panel.PhysicalDevice(), &properties);
    const VkMemoryPropertyFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0; i < properties.memoryTypeCount; ++i) {
        if (!(required.memoryTypeBits & (1u << i)) || (properties.memoryTypes[i].propertyFlags & flags) != flags)
            continue;
        VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        allocation.allocationSize = required.size;
        allocation.memoryTypeIndex = i;
        return Check(vkAllocateMemory(device, &allocation, nullptr, &memory), "immediate buffer memory") &&
               Check(vkBindBufferMemory(device, buffer, memory, 0), "immediate buffer binding") &&
               Check(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, &mapped), "immediate buffer map");
    }
    std::fputs("No host-coherent memory for immediate vertices\n", stderr);
    return false;
}

bool Immediate::CreateTexture(Texture &texture, const ImmediateTexture &source)
{
    const auto extent = source.extent;
    const VkDeviceSize pixels = VkDeviceSize(extent.width) * extent.height;
    if (!source.rgba || !pixels || pixels > SampleStart / 4) {
        std::fputs("RGBA texture exceeds immediate upload buffer\n", stderr);
        return false;
    }
    std::memcpy(mapped, source.rgba, size_t(pixels * 4));
    const auto device = panel.Device();
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = VK_FORMAT_R8G8B8A8_UNORM;
    image.extent = {extent.width, extent.height, 1};
    image.mipLevels = image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.tiling = VK_IMAGE_TILING_OPTIMAL;
    image.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    image.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (!Check(vkCreateImage(device, &image, nullptr, &texture.image), "RGBA texture image"))
        return false;
    VkMemoryRequirements required{};
    vkGetImageMemoryRequirements(device, texture.image, &required);
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(panel.PhysicalDevice(), &properties);
    uint32_t type = 0;
    for (; type < properties.memoryTypeCount; ++type) {
        if ((required.memoryTypeBits & (1u << type)) &&
            (properties.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
            break;
    }
    if (type == properties.memoryTypeCount)
        return false;
    VkMemoryAllocateInfo allocate{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocate.allocationSize = required.size;
    allocate.memoryTypeIndex = type;
    if (!Check(vkAllocateMemory(device, &allocate, nullptr, &texture.memory), "RGBA texture memory") ||
        !Check(vkBindImageMemory(device, texture.image, texture.memory, 0), "RGBA texture binding"))
        return false;
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = texture.image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = image.format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkSamplerCreateInfo sampling{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sampling.minFilter = sampling.magFilter = source.linearRepeat ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    sampling.addressModeU = sampling.addressModeV = sampling.addressModeW =
        source.linearRepeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (!Check(vkCreateImageView(device, &view, nullptr, &texture.view), "RGBA texture view") ||
        !Check(vkCreateSampler(device, &sampling, nullptr, &texture.sampler), "RGBA texture sampler"))
        return false;

    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    poolInfo.queueFamilyIndex = panel.QueueFamily();
    VkCommandPool pool = VK_NULL_HANDLE;
    if (!Check(vkCreateCommandPool(device, &poolInfo, nullptr, &pool), "texture upload command pool"))
        return false;
    VkCommandBufferAllocateInfo commandsInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    commandsInfo.commandPool = pool;
    commandsInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    commandsInfo.commandBufferCount = 1;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    bool success = Check(vkAllocateCommandBuffers(device, &commandsInfo, &commands), "texture upload commands") &&
                   Check(vkBeginCommandBuffer(commands, &begin), "texture upload begin");
    if (success) {
        VkImageMemoryBarrier transition{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        transition.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        transition.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        transition.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        transition.srcQueueFamilyIndex = transition.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        transition.image = texture.image;
        transition.subresourceRange = view.subresourceRange;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &transition);
        VkBufferImageCopy copy{};
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageExtent = image.extent;
        vkCmdCopyBufferToImage(commands, buffer, texture.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        transition.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        transition.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        transition.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        transition.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &transition);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &commands;
        success = Check(vkEndCommandBuffer(commands), "texture upload end") &&
                  Check(vkQueueSubmit(panel.Queue(), 1, &submit, VK_NULL_HANDLE), "texture upload submit") &&
                  Check(vkQueueWaitIdle(panel.Queue()), "texture upload wait");
    }
    vkDestroyCommandPool(device, pool, nullptr);
    return success;
}

bool Immediate::CreateDescriptors(bool spatial, const float *matrices)
{
    const auto device = panel.Device();
    const VkDescriptorSetLayoutBinding bindings[] = {
        {0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
    };
    VkDescriptorSetLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layoutInfo.bindingCount = 2;
    layoutInfo.pBindings = bindings;
    if (!Check(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &descriptorLayout), "immediate descriptors"))
        return false;
    const auto count = uint32_t(textures.size());
    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count},
    };
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = count;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = sizes;
    if (!Check(vkCreateDescriptorPool(device, &poolInfo, nullptr, &descriptorPool), "immediate descriptor pool"))
        return false;
    VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocate.descriptorPool = descriptorPool;
    const std::vector<VkDescriptorSetLayout> layouts(count, descriptorLayout);
    std::vector<VkDescriptorSet> sets(count);
    allocate.descriptorSetCount = count;
    allocate.pSetLayouts = layouts.data();
    if (!Check(vkAllocateDescriptorSets(device, &allocate, sets.data()), "immediate descriptor sets"))
        return false;
    VkPhysicalDeviceProperties gpu{};
    vkGetPhysicalDeviceProperties(panel.PhysicalDevice(), &gpu);
    if (UniformStart % gpu.limits.minUniformBufferOffsetAlignment != 0)
        return false;
    const VkDescriptorBufferInfo uniformInfo{buffer, UniformStart, sizeof(ImmediateUniforms)};
    for (size_t i = 0; i < textures.size(); ++i) {
        auto &texture = textures[i];
        texture.set = sets[i];
        const VkDescriptorImageInfo imageInfo{texture.sampler, texture.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writes[] = {
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, texture.set, 0, 0, 1,
             VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &uniformInfo, nullptr},
            {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, texture.set, 1, 0, 1,
             VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &imageInfo, nullptr, nullptr},
        };
        vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
    }
    const auto extent = panel.Extent();
    ImmediateUniforms uniforms{};
    uniforms.alpha[1] = 2.0f;
    uniforms.fog[3] = 1.0f;
    if (matrices) {
        std::memcpy(uniforms.projection, matrices, sizeof(uniforms.projection));
        std::memcpy(uniforms.view, matrices + 16, sizeof(uniforms.view));
        std::memcpy(uniforms.world, matrices + 32, sizeof(uniforms.world));
    } else if (spatial)
        for (unsigned axis = 0; axis < 4; ++axis)
            uniforms.projection[axis * 5] = uniforms.view[axis * 5] = uniforms.world[axis * 5] = 1.0f;
    uniforms.transform[0] = 2.0f / extent.width;
    uniforms.transform[1] = -2.0f / extent.height;
    uniforms.transform[2] = -1.0f;
    uniforms.transform[3] = 1.0f;
    std::memcpy(static_cast<unsigned char *>(mapped) + UniformStart, &uniforms, sizeof(uniforms));
    return true;
}

bool Immediate::CreatePipeline(const char *vertexSpv, const char *fragmentSpv, bool depthTest, bool spatial)
{
    const auto device = panel.Device();
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &descriptorLayout;
    if (!Check(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout), "immediate pipeline layout"))
        return false;
    const auto vertex = ReadShader(device, vertexSpv);
    const auto fragment = ReadShader(device, fragmentSpv);
    bool success = false;
    if (vertex && fragment) {
        VkPipelineShaderStageCreateInfo stages[] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
             vertex, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
             fragment, "main", nullptr},
        };
        const VkVertexInputBindingDescription binding{0, sizeof(ImmediateVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        const VkVertexInputAttributeDescription attributes[] = {
            {0, 0, spatial ? VK_FORMAT_R32G32B32_SFLOAT : VK_FORMAT_R32G32B32A32_SFLOAT,
             offsetof(ImmediateVertex, x)},
            {2, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(ImmediateVertex, r)},
            {5, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ImmediateVertex, u)},
        };
        VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        input.vertexBindingDescriptionCount = 1;
        input.pVertexBindingDescriptions = &binding;
        input.vertexAttributeDescriptionCount = 3;
        input.pVertexAttributeDescriptions = attributes;
        VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        const auto extent = panel.Extent();
        VkViewport viewport{0, 0, float(extent.width), float(extent.height), 0, 1};
        VkRect2D scissor{{0, 0}, extent};
        VkPipelineViewportStateCreateInfo viewportState{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        viewportState.viewportCount = viewportState.scissorCount = 1;
        viewportState.pViewports = &viewport;
        viewportState.pScissors = &scissor;
        VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend{};
        blend.blendEnable = VK_TRUE;
        blend.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.colorBlendOp = VK_BLEND_OP_ADD;
        blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blend.alphaBlendOp = VK_BLEND_OP_ADD;
        blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                               VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blends{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        blends.attachmentCount = 1;
        blends.pAttachments = &blend;
        const auto format = panel.Format();
        VkPipelineRenderingCreateInfo target{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        target.colorAttachmentCount = 1;
        target.pColorAttachmentFormats = &format;
        target.depthAttachmentFormat = panel.DepthFormat();
        VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
        depth.depthTestEnable = depthTest;
        depth.depthWriteEnable = depthTest;
        depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        info.pNext = &target;
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = &input;
        info.pInputAssemblyState = &assembly;
        info.pViewportState = &viewportState;
        info.pRasterizationState = &raster;
        info.pMultisampleState = &samples;
        info.pColorBlendState = &blends;
        info.pDepthStencilState = &depth;
        info.layout = layout;
        success = Check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline),
                        "immediate pipeline");
    }
    if (fragment)
        vkDestroyShaderModule(device, fragment, nullptr);
    if (vertex)
        vkDestroyShaderModule(device, vertex, nullptr);
    return success;
}

void Immediate::BeginFrame()
{
    usedVertices = 0;
    usedIndices = 0;
}

void Immediate::SetCamera(const float *projectionAndView)
{
    static_assert(offsetof(ImmediateUniforms, view) ==
                  offsetof(ImmediateUniforms, projection) + sizeof(ImmediateUniforms::projection));
    auto *destination = static_cast<uint8_t *>(mapped) + UniformStart + offsetof(ImmediateUniforms, projection);
    std::memcpy(destination, projectionAndView, sizeof(float) * 32);
}

void Immediate::BeginDraws(VkCommandBuffer target)
{
    drawCommands = target;
    const VkDeviceSize vertexOffset = 0;
    vkCmdBindPipeline(target, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    vkCmdBindVertexBuffers(target, 0, 1, &buffer, &vertexOffset);
    vkCmdBindIndexBuffer(target, buffer, IndexStart, VK_INDEX_TYPE_UINT16);
    boundMaterial = size_t(-1);
}

bool Immediate::SampleColor(VkOffset2D sample)
{
    return panel.CopyColorSamples(buffer, SampleStart, sample);
}

bool Immediate::PrintColorSamples(VkOffset2D sample) const
{
    if (!Check(vkQueueWaitIdle(panel.Queue()), "color sample wait"))
        return false;
    const auto *bytes = static_cast<const uint8_t *>(mapped) + SampleStart;
    const unsigned red = panel.Format() == VK_FORMAT_B8G8R8A8_UNORM ? 2 : 0;
    const unsigned blue = 2 - red;
    std::printf("Vulkan color samples: corner=%u,%u,%u pixel(%d,%d)=%u,%u,%u\n",
                unsigned(bytes[red]), unsigned(bytes[1]), unsigned(bytes[blue]),
                int(sample.x), int(sample.y),
                unsigned(bytes[4 + red]), unsigned(bytes[5]), unsigned(bytes[4 + blue]));
    return true;
}

bool Immediate::Draw(const ImmediateVertex *vertices, uint32_t vertexCount,
                     const uint16_t *indices, uint32_t indexCount, size_t material)
{
    Range range{};
    return Upload(vertices, vertexCount, indices, indexCount, range) && Draw(range, material);
}

bool Immediate::Upload(const ImmediateVertex *vertices, uint32_t vertexCount,
                       const uint16_t *indices, uint32_t indexCount, Range &range)
{
    if (!vertexCount || !indexCount ||
        vertexCount > MaxVertices - usedVertices || indexCount > MaxIndices - usedIndices)
        return false;
    range = {usedVertices * sizeof(*vertices), IndexStart + usedIndices * sizeof(*indices), indexCount};
    auto *base = static_cast<unsigned char *>(mapped);
    std::memcpy(base + range.vertexOffset, vertices, vertexCount * sizeof(*vertices));
    std::memcpy(base + range.indexOffset, indices, indexCount * sizeof(*indices));
    usedVertices += vertexCount;
    usedIndices += indexCount;
    return true;
}

bool Immediate::Draw(const Range &range, size_t material)
{
    if (material >= textures.size())
        return false;
    if (boundMaterial != material) {
        vkCmdBindDescriptorSets(drawCommands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1,
                                &textures[material].set, 0, nullptr);
        boundMaterial = material;
    }
    vkCmdDrawIndexed(drawCommands, range.indexCount, 1,
                     uint32_t((range.indexOffset - IndexStart) / sizeof(uint16_t)),
                     int32_t(range.vertexOffset / sizeof(ImmediateVertex)), 0);
    return true;
}

} // namespace re3::vulkan
