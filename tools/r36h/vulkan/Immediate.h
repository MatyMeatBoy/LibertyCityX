#pragma once

#include "Panel.h"

namespace re3::vulkan {

struct ImmediateVertex {
    float x, y, z, w;
    uint8_t r, g, b, a;
    float u, v;
};
struct ImmediateTexture {
    const uint8_t *rgba;
    VkExtent2D extent;
    bool linearRepeat;
};

// The position, color and UV have the same byte layout as librw's Im2DVertex.
class Immediate
{
public:
    struct Range {
        VkDeviceSize vertexOffset, indexOffset;
        uint32_t indexCount;
    };
    explicit Immediate(Panel &panel) : panel(panel) {}
    ~Immediate();
    Immediate(const Immediate &) = delete;
    Immediate &operator=(const Immediate &) = delete;

    bool Open(const char *vertexSpv, const char *fragmentSpv, bool depthTest = false,
              const std::vector<ImmediateTexture> &sources = {},
              bool spatial = false, const float *matrices = nullptr);
    void BeginFrame();
    void BeginDraws(VkCommandBuffer target);
    void SetCamera(const float *projectionAndView);
    bool Upload(const ImmediateVertex *vertices, uint32_t vertexCount, const uint16_t *indices,
                uint32_t indexCount, Range &range);
    bool Draw(const Range &range, size_t material = 0);
    bool Draw(const ImmediateVertex *vertices, uint32_t vertexCount, const uint16_t *indices,
              uint32_t indexCount, size_t material = 0);
    bool SampleColor(VkOffset2D sample);
    bool PrintColorSamples(VkOffset2D sample) const;

private:
    bool CreateBuffers();
    struct Texture {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkSampler sampler = VK_NULL_HANDLE;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    bool CreateTexture(Texture &texture, const ImmediateTexture &source);
    bool CreateDescriptors(bool spatial, const float *matrices);
    bool CreatePipeline(const char *vertexSpv, const char *fragmentSpv, bool depthTest, bool spatial);

    Panel &panel;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void *mapped = nullptr;
    std::vector<Texture> textures;
    VkDescriptorSetLayout descriptorLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    uint32_t usedVertices = 0;
    uint32_t usedIndices = 0;
    size_t boundMaterial = size_t(-1);
    VkCommandBuffer drawCommands = VK_NULL_HANDLE;
};

} // namespace re3::vulkan
