#include "NativeRaster.h"

#ifdef RE3_NATIVE_VULKAN
#include <rw.h>

#include "Texture.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <map>
#include <memory>
#include <unordered_map>
#include <vector>

namespace re3::vulkan {
namespace {
using rw::Raster;

struct Mip
{
    int width;
    int height;
    std::vector<uint8_t> pixels;
    bool written = false;
};

struct RasterData
{
    std::vector<Mip> mips;
    std::unique_ptr<Texture> gpu;
    int locked = -1;
    bool dirty = false;
    bool alpha = false;
    bool gpuAlpha = false;
};

std::unordered_map<Raster *, RasterData> rasters;
std::vector<std::unique_ptr<TextureStaging>> staging;
std::vector<std::unique_ptr<Texture>> retired;
std::map<std::pair<uint32_t, uint32_t>, VkSampler> samplers;
VkDevice samplerDevice = VK_NULL_HANDLE;
rw::bool32 palettedD3D8Rasters = 1;
bool installed = false;

void *DestroyRaster(void *object, rw::int32, rw::int32)
{
    const auto found = rasters.find(static_cast<Raster *>(object));
    if (found != rasters.end()) {
        if (found->second.gpu)
            retired.push_back(std::move(found->second.gpu));
        rasters.erase(found);
    }
    return object;
}

Raster *CreateRaster(Raster *raster)
{
    if (raster->width == 0 || raster->height == 0) {
        raster->flags |= Raster::DONTALLOCATE;
        return raster;
    }
    if (raster->type == Raster::CAMERA || raster->type == Raster::ZBUFFER ||
        (raster->flags & Raster::DONTALLOCATE))
        return raster;

    if (raster->type != Raster::TEXTURE && raster->type != Raster::NORMAL &&
        raster->type != Raster::CAMERATEXTURE) {
        raster->destroy();
        return nullptr;
    }
    if (raster->width <= 0 || raster->width > std::numeric_limits<int>::max() / 4 ||
        raster->height <= 0 ||
        size_t(raster->height) > std::numeric_limits<size_t>::max() / (size_t(raster->width) * 4)) {
        raster->destroy();
        return nullptr;
    }

    // Match the GLES raster representation exposed to callers that lock textures.
    const int format = raster->format & 0xF00;
    auto &data = rasters[raster];
    data.alpha = format == Raster::DEFAULT || Raster::formatHasAlpha(format);
    raster->depth = 32;
    raster->stride = raster->width * 4;
    raster->format = (raster->format & (Raster::AUTOMIPMAP | Raster::MIPMAP)) |
                     (data.alpha ? Raster::C8888 : Raster::C888);

    const int count = (raster->format & Raster::MIPMAP) ?
        Raster::calculateNumLevels(raster->width, raster->height) : 1;
    for (int level = 0; level < count; ++level)
        data.mips.push_back({std::max(1, raster->width >> level), std::max(1, raster->height >> level), {}});
    return raster;
}

rw::uint8 *LockRaster(Raster *raster, rw::int32 level, rw::int32 mode)
{
    auto found = rasters.find(raster);
    if (found == rasters.end() || level < 0 || size_t(level) >= found->second.mips.size() ||
        found->second.locked >= 0 || !(mode & (Raster::LOCKREAD | Raster::LOCKWRITE)))
        return nullptr;

    auto &data = found->second;
    auto &mip = data.mips[level];
    if (mip.pixels.empty()) {
        mip.pixels.resize(size_t(mip.width) * mip.height * 4);
        for (size_t alpha = 3; alpha < mip.pixels.size(); alpha += 4)
            mip.pixels[alpha] = 255;
    }
    data.locked = level;
    raster->originalWidth = raster->width;
    raster->originalHeight = raster->height;
    raster->originalStride = raster->stride;
    raster->originalPixels = raster->pixels;
    raster->width = mip.width;
    raster->height = mip.height;
    raster->stride = mip.width * 4;
    raster->pixels = mip.pixels.data();
    if (mode & Raster::LOCKREAD)
        raster->privateFlags |= Raster::PRIVATELOCK_READ;
    if (mode & Raster::LOCKWRITE)
        raster->privateFlags |= Raster::PRIVATELOCK_WRITE;
    return raster->pixels;
}

void UnlockRaster(Raster *raster, rw::int32 level)
{
    auto found = rasters.find(raster);
    if (found == rasters.end() || level < 0 || found->second.locked != level)
        return;

    auto &data = found->second;
    if (raster->privateFlags & Raster::PRIVATELOCK_WRITE) {
        auto &mip = data.mips[level];
        mip.written = true;
        data.dirty = true;
        if (level == 0) {
            data.alpha = false;
            for (size_t alpha = 3; alpha < mip.pixels.size() && !data.alpha; alpha += 4)
                data.alpha = mip.pixels[alpha] != 255;
        }
    }
    data.locked = -1;
    raster->width = raster->originalWidth;
    raster->height = raster->originalHeight;
    raster->stride = raster->originalStride;
    raster->pixels = raster->originalPixels;
    raster->privateFlags &= ~(Raster::PRIVATELOCK_READ | Raster::PRIVATELOCK_WRITE);
}

rw::int32 RasterLevels(Raster *raster)
{
    const auto found = rasters.find(raster);
    return found == rasters.end() ? 1 : static_cast<rw::int32>(found->second.mips.size());
}

bool SupportedImage(const rw::Image *image)
{
    if (!image || !image->pixels || image->width <= 0 || image->height <= 0 ||
        image->bpp <= 0 || image->stride < 0 || image->width > image->stride / image->bpp)
        return false;
    switch (image->depth) {
    case 4:
    case 8: return image->bpp == 1 && image->palette;
    case 16: return image->bpp == 2;
    case 24: return image->bpp == 3;
    case 32: return image->bpp == 4;
    default: return false;
    }
}

rw::bool32 FindRasterFormat(rw::Image *image, rw::int32 type, rw::int32 *width,
                           rw::int32 *height, rw::int32 *depth, rw::int32 *format)
{
    if (!SupportedImage(image) ||
        (type != Raster::TEXTURE && type != Raster::NORMAL && type != Raster::CAMERATEXTURE))
        return 0;
    *width = image->width;
    *height = image->height;
    *depth = 32;
    *format = type | (image->hasAlpha() ? Raster::C8888 : Raster::C888);
    return 1;
}

rw::bool32 FromImage(Raster *raster, rw::Image *image)
{
    if (!SupportedImage(image) || image->width != raster->width || image->height != raster->height)
        return 0;
    const bool acquire = raster->pixels == nullptr;
    if (acquire && !LockRaster(raster, 0, Raster::LOCKWRITE | Raster::LOCKNOFETCH))
        return 0;
    if (!(raster->privateFlags & Raster::PRIVATELOCK_WRITE))
        return 0;

    for (int y = 0; y < image->height; ++y) {
        // These shaders keep librw GLSL's 1-v lookup. Match GL's lock row order.
        uint8_t *input = image->pixels + size_t(image->height - 1 - y) * image->stride;
        uint8_t *output = raster->pixels + size_t(y) * raster->stride;
        for (int x = 0; x < image->width; ++x, input += image->bpp, output += 4) {
            switch (image->depth) {
            case 4:
            case 8:
                std::memcpy(output, image->palette + (*input % (1 << image->depth)) * 4, 4);
                break;
            case 16: rw::conv_RGBA8888_from_ARGB1555(output, input); break;
            case 24: rw::conv_RGBA8888_from_RGB888(output, input); break;
            case 32: std::memcpy(output, input, 4); break;
            }
        }
    }
    if (acquire)
        UnlockRaster(raster, 0);
    return 1;
}

rw::Image *ToImage(Raster *raster)
{
    const bool acquire = raster->pixels == nullptr;
    if (acquire && !LockRaster(raster, 0, Raster::LOCKREAD))
        return nullptr;
    auto *image = rw::Image::create(raster->width, raster->height, 32);
    image->allocate();
    for (int y = 0; y < image->height; ++y)
        std::memcpy(image->pixels + size_t(image->height - 1 - y) * image->stride,
                    raster->pixels + size_t(y) * raster->stride, size_t(image->width) * 4);
    if (acquire)
        UnlockRaster(raster, 0);
    return image;
}

} // namespace

void RegisterNativeRasterPlugin()
{
    constexpr rw::uint32 NativeRasterPlugin = 0x52333656;
    Raster::registerPlugin(0, NativeRasterPlugin, nullptr, DestroyRaster, nullptr);
}

void InstallNativeRasterDriver()
{
    if (!installed) {
        // Ask the D3D8 reader to expand TXD palettes, including XRGB's unused alpha byte.
        palettedD3D8Rasters = rw::d3d::isP8supported;
        rw::d3d::isP8supported = 0;
        installed = true;
    }
    auto &driver = *rw::engine->driver[rw::PLATFORM_GL3];
    driver.rasterCreate = CreateRaster;
    driver.rasterLock = LockRaster;
    driver.rasterUnlock = UnlockRaster;
    driver.rasterLockPalette = [](Raster *, rw::int32) -> rw::uint8 * { return nullptr; };
    driver.rasterUnlockPalette = [](Raster *) {};
    driver.rasterNumLevels = RasterLevels;
    driver.imageFindRasterFormat = FindRasterFormat;
    driver.rasterFromImage = FromImage;
    driver.rasterToImage = ToImage;
}

VkResult UploadNativeRasters(VkPhysicalDevice physical, VkDevice device, VkCommandBuffer commands)
{
    staging.clear();
    retired.clear();
    samplerDevice = device;
    for (auto &entry : rasters) {
        auto &data = entry.second;
        if (!data.dirty || data.locked >= 0 || !data.mips[0].written)
            continue;

        TextureSource source;
        source.extent = {uint32_t(data.mips[0].width), uint32_t(data.mips[0].height)};
        for (const auto &mip : data.mips) {
            if (!mip.written)
                break;
            source.levels.push_back({mip.pixels.data(), mip.pixels.size(), size_t(mip.width) * 4});
        }
        source.generateMipmaps = source.levels.size() == 1 && data.mips.size() > 1 &&
                                 (entry.first->format & Raster::AUTOMIPMAP);
        auto texture = std::make_unique<Texture>();
        auto upload = std::make_unique<TextureStaging>();
        const VkResult result = texture->Upload(physical, device, commands, source, *upload);
        if (result != VK_SUCCESS)
            return result;
        data.gpu = std::move(texture);
        data.gpuAlpha = data.alpha;
        data.dirty = false;
        staging.push_back(std::move(upload));
    }
    return VK_SUCCESS;
}

bool ResolveNativeRaster(rw::Texture *texture, VkDescriptorImageInfo &descriptor, bool &hasAlpha)
{
    return texture && ResolveNativeRaster(texture->raster, texture->filterAddressing, descriptor, hasAlpha);
}

bool ResolveNativeRaster(rw::Raster *raster, uint32_t filterAddressing,
                         VkDescriptorImageInfo &descriptor, bool &hasAlpha)
{
    const auto found = rasters.find(raster);
    if (found == rasters.end() || !found->second.gpu)
        return false;
    auto &data = found->second;
    const auto key = std::make_pair(filterAddressing & 0xffff, data.gpu->LevelCount());
    auto sample = samplers.find(key);
    if (sample == samplers.end()) {
        VkSampler sampler;
        if (CreateTextureSampler(samplerDevice, key.first, key.second, &sampler) != VK_SUCCESS)
            return false;
        sample = samplers.emplace(key, sampler).first;
    }
    descriptor = data.gpu->Descriptor();
    descriptor.sampler = sample->second;
    hasAlpha = data.gpuAlpha;
    return true;
}

void ReleaseNativeRasters()
{
    if (installed) {
        rw::d3d::isP8supported = palettedD3D8Rasters;
        installed = false;
    }
    retired.clear();
    staging.clear();
    for (auto &entry : rasters) {
        entry.second.gpu.reset();
        entry.second.dirty = true;
    }
    for (const auto &sample : samplers)
        vkDestroySampler(samplerDevice, sample.second, nullptr);
    samplers.clear();
    samplerDevice = VK_NULL_HANDLE;
}

} // namespace re3::vulkan
#endif
