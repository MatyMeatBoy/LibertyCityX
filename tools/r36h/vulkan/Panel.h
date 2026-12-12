#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <vector>

#ifdef RE3_NATIVE_VULKAN
struct SDL_Window;
#endif

namespace re3::vulkan {

class Panel
{
public:
    Panel();
    ~Panel();
    Panel(const Panel &) = delete;
    Panel &operator=(const Panel &) = delete;

    bool Open(VkExtent2D requestedExtent, uint32_t refreshMilliHz);
#ifdef RE3_NATIVE_VULKAN
    bool OpenWindow(SDL_Window *window);
#endif
    bool BeginFrame();
    bool Present();
    void SetGameplay(bool gameplay);
    VkCommandBuffer AllocateSecondary();
    bool CopyColorSamples(VkBuffer destination, VkDeviceSize offset, VkOffset2D sample);

    VkDevice Device() const { return device; }
    VkPhysicalDevice PhysicalDevice() const { return physical; }
    VkQueue Queue() const { return queue; }
    uint32_t QueueFamily() const { return family; }
    VkCommandBuffer Commands() const { return commands; }
    bool SupportsColorCopy() const { return canCopyColor; }
    VkImage ColorImage() const { return images[imageIndex]; }
    VkImageView ColorView() const { return views[imageIndex]; }
    VkExtent2D Extent() const { return extent; }
    VkFormat Format() const { return format; }
    VkImageView DepthView() const { return depthView; }
    VkFormat DepthFormat() const { return depthFormat; }

private:
    bool OpenDisplay(VkExtent2D requestedExtent, uint32_t refreshMilliHz);
    bool OpenDevice();
    bool OpenSwapchain();
    bool OpenCommands();
    bool OpenDepth();
    void OpenGpuTrace();
    struct GpuTrace;
    std::unique_ptr<GpuTrace> gpuTrace;

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D extent = {};
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkImage depthImage = VK_NULL_HANDLE;
    VkDeviceMemory depthMemory = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkSemaphore> rendered;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence frameFence = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE;
    uint32_t imageIndex = 0;
    bool canCopyColor = false;
    bool copiedColor = false;
};

} // namespace re3::vulkan
