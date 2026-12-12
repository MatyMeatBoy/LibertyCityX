#pragma once

#include "Panel.h"
#include "Texture.h"

#include <memory>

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
              bool spatial = false, const float *matrices = nullptr, bool liveTextures = false);
    bool BeginFrame();
    void BeginDraws(VkCommandBuffer target);
    void SetCamera(const float *projectionAndView);
    void SetWorld(const float *world);
    void SetEffectParameters(const float *first, const float *second = nullptr);
    bool Upload(const ImmediateVertex *vertices, uint32_t vertexCount, const uint16_t *indices,
                uint32_t indexCount, Range &range);
    bool Draw(const Range &range, size_t material = 0);
    bool Draw(const ImmediateVertex *vertices, uint32_t vertexCount, const uint16_t *indices,
              uint32_t indexCount, size_t material = 0);
    bool DrawTextured(const ImmediateVertex *vertices, uint32_t vertexCount, const uint16_t *indices,
                      uint32_t indexCount, const VkDescriptorImageInfo &image);
    bool SampleColor(VkOffset2D sample);
    bool PrintColorSamples(VkOffset2D sample) const;

private:
    bool CreateBuffers();
    bool CreateTextures(const std::vector<ImmediateTexture> &sources);
    bool CreateDescriptors(bool spatial, const float *matrices, bool liveTextures);
    void WriteDescriptor(VkDescriptorSet set, const VkDescriptorImageInfo &image);
    bool DrawWithSet(const Range &range, VkDescriptorSet set);
    bool CreatePipeline(const char *vertexSpv, const char *fragmentSpv, bool depthTest, bool spatial);

    Panel &panel;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    void *mapped = nullptr;
    std::vector<std::unique_ptr<Texture>> textures;
    std::vector<VkDescriptorSet> materialSets;
    VkDescriptorSetLayout descriptorLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    struct LiveMaterial {
        VkDescriptorImageInfo image;
        VkDescriptorSet set;
    };
    std::vector<LiveMaterial> liveMaterials;
    VkDescriptorPool livePool = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    uint32_t usedVertices = 0;
    uint32_t usedIndices = 0;
    VkDescriptorSet boundSet = VK_NULL_HANDLE;
    VkCommandBuffer drawCommands = VK_NULL_HANDLE;
};

} // namespace re3::vulkan
