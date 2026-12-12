#pragma once

#ifdef RE3_NATIVE_VULKAN
#include <vulkan/vulkan.h>
#include <cstdint>

namespace rw { struct Raster; struct Texture; }

namespace re3::vulkan {

// Register before Engine::open and install the callbacks after Engine::start.
void RegisterNativeRasterPlugin();
void InstallNativeRasterDriver();

// The one-frame-in-flight caller must wait for its previous submission first.
// Record transfers before rendering. Resources remain resident through the next fence.
VkResult UploadNativeRasters(VkPhysicalDevice physical, VkDevice device, VkCommandBuffer commands);
bool ResolveNativeRaster(rw::Texture *texture, VkDescriptorImageInfo &descriptor, bool &hasAlpha);
bool ResolveNativeRaster(rw::Raster *raster, uint32_t filterAddressing,
                         VkDescriptorImageInfo &descriptor, bool &hasAlpha);
void ReleaseNativeRasters();

} // namespace re3::vulkan
#endif
