#pragma once

#include "Panel.h"

namespace re3::vulkan {

struct ImmediateVertex {
    float x, y, z, w;
    uint8_t r, g, b, a;
    float u, v;
};

// The position, color and UV have the same byte layout as librw's Im2DVertex.
class Immediate
{
public:
    explicit Immediate(Panel &panel) : panel(panel) {}
    ~Immediate();
    Immediate(const Immediate &) = delete;
    Immediate &operator=(const Immediate &) = delete;

    bool Open(const char *vertexSpv, const char *fragmentSpv, bool depthTest = false,
              const uint8_t *rgba = nullptr, VkExtent2D textureExtent = {1, 1},
              bool spatial = false, const float *matrices = nullptr, bool linearRepeat = false);
    void BeginFrame();
    bool Draw(const ImmediateVertex *vertices, uint32_t vertexCount, const uint16_t *indices, uint32_t indexCount);
    bool SampleColor(VkOffset2D sample);
    bool PrintColorSamples(VkOffset2D sample) const;

private:
    bool CreateBuffers();
    bool CreateTexture(const uint8_t *rgba, VkExtent2D extent, bool linearRepeat);
    bool CreateDescriptors(bool spatial, const float *matrices);
    bool CreatePipeline(const char *vertexSpv, const char *fragmentSpv, bool depthTest, bool spatial);

    Panel &panel;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void *mapped = nullptr;
    VkImage textureImage = VK_NULL_HANDLE;
    VkDeviceMemory textureMemory = VK_NULL_HANDLE;
    VkImageView textureView = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptorLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    uint32_t usedVertices = 0;
    uint32_t usedIndices = 0;
};

} // namespace re3::vulkan
