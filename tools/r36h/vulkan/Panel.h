#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

namespace re3::vulkan {

class Panel
{
public:
    Panel() = default;
    ~Panel();
    Panel(const Panel &) = delete;
    Panel &operator=(const Panel &) = delete;

    bool Open(VkExtent2D requestedExtent, uint32_t refreshMilliHz);
    bool BeginFrame();
    bool Present();
    bool CopyColorSamples(VkBuffer destination, VkDeviceSize offset);

    VkDevice Device() const { return device; }
    VkPhysicalDevice PhysicalDevice() const { return physical; }
    VkQueue Queue() const { return queue; }
    uint32_t QueueFamily() const { return family; }
    VkCommandBuffer Commands() const { return commands; }
    VkImageView ColorView() const { return views[imageIndex]; }
    VkExtent2D Extent() const { return extent; }
    VkFormat Format() const { return format; }

private:
    bool OpenDisplay(VkExtent2D requestedExtent, uint32_t refreshMilliHz);
    bool OpenDevice();
    bool OpenSwapchain();
    bool OpenCommands();

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t family = 0;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkExtent2D extent = {};
    VkFormat format = VK_FORMAT_UNDEFINED;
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
