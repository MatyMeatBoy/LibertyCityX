#pragma once

// Records Vulkan commands on a second thread. On Mali the driver spends about
// a third of the render thread inside vkCmd*; the game pushes compact copies
// here and a worker forwards them in order. vkEndCommandBuffer waits for it.
// Include this header after every other one: it redirects the vkCmd* names.
// RE3_VK_RECORD_THREAD=0 calls the driver directly.

#include <vulkan/vulkan.h>

#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <thread>
#include <type_traits>

namespace re3::vulkan::recorder {

class Recorder {
public:
    static Recorder &Get()
    {
        static Recorder instance;
        return instance;
    }

    // Function must be trivially copyable and own everything it needs, except
    // for one optional array, which is copied after it.
    template <typename Function>
    void Push(Function function, const void *array = nullptr, size_t bytes = 0)
    {
        static_assert(std::is_trivially_copyable_v<Function> && alignof(Function) <= Alignment);
        if (!threaded) {
            function(array);
            return;
        }
        constexpr size_t head = Align(sizeof(Entry)) + Align(sizeof(Function));
        const size_t size = head + Align(bytes);
        if (size > Capacity) {
            Drain();
            function(array);
            return;
        }
        if (used + size > Capacity)
            Drain();
        auto *at = storage.get() + used;
        new (at) Entry{&Run<Function>, uint32_t(size)};
        std::memcpy(at + Align(sizeof(Entry)), &function, sizeof(function));
        if (bytes)
            std::memcpy(at + head, array, bytes);
        used += size;
        if (used - announced >= PublishBytes)
            Publish();
    }

    void Drain()
    {
        if (!threaded || !used)
            return;
        Publish();
        for (unsigned spin = 0; completed.load(std::memory_order_acquire) != used; ++spin) {
            if (spin < 64)
                continue;
            std::this_thread::yield();
        }
        // The worker is idle at the same offset, so both sides restart at zero.
        used = announced = 0;
        {
            std::lock_guard<std::mutex> lock(mutex);
            published.store(0, std::memory_order_relaxed);
            completed.store(0, std::memory_order_relaxed);
            ++epoch;
        }
    }

private:
    struct Entry {
        void (*run)(const unsigned char *);
        uint32_t size;
    };
    static constexpr size_t Alignment = 16;
    static constexpr size_t Capacity = 2 * 1024 * 1024;
    static constexpr size_t PublishBytes = 4096;
    static constexpr size_t Align(size_t value) { return (value + Alignment - 1) & ~(Alignment - 1); }

    template <typename Function>
    static void Run(const unsigned char *at)
    {
        alignas(Function) unsigned char copy[sizeof(Function)];
        std::memcpy(copy, at + Align(sizeof(Entry)), sizeof(Function));
        (*std::launder(reinterpret_cast<Function *>(copy)))(at + Align(sizeof(Entry)) + Align(sizeof(Function)));
    }

    Recorder()
    {
        const char *setting = std::getenv("RE3_VK_RECORD_THREAD");
        if (setting && std::strcmp(setting, "0") == 0)
            return;
        storage.reset(new (std::align_val_t(Alignment)) unsigned char[Capacity]);
        threaded = true;
        worker = std::thread([this] { Work(); });
    }

    ~Recorder()
    {
        if (!threaded)
            return;
        Drain();
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        wake.notify_one();
        worker.join();
    }

    void Publish()
    {
        if (announced == used)
            return;
        announced = used;
        {
            std::lock_guard<std::mutex> lock(mutex);
            published.store(used, std::memory_order_release);
            if (!sleeping)
                return;
        }
        wake.notify_one();
    }

    void Work()
    {
        size_t position = 0;
        uint64_t seen = 0;
        for (;;) {
            size_t end;
            {
                std::unique_lock<std::mutex> lock(mutex);
                if (seen != epoch) {
                    seen = epoch;
                    position = 0;
                }
                if (published.load(std::memory_order_relaxed) == position) {
                    sleeping = true;
                    wake.wait(lock, [&] {
                        return stopping || (published.load(std::memory_order_relaxed) != (seen == epoch ? position : 0));
                    });
                    sleeping = false;
                    if (stopping)
                        return;
                    if (seen != epoch) {
                        seen = epoch;
                        position = 0;
                    }
                }
                end = published.load(std::memory_order_acquire);
            }
            while (position != end) {
                const auto *at = storage.get() + position;
                const auto *entry = std::launder(reinterpret_cast<const Entry *>(at));
                entry->run(at);
                position += entry->size;
            }
            completed.store(position, std::memory_order_release);
        }
    }

    struct Release {
        void operator()(unsigned char *data) const { ::operator delete[](data, std::align_val_t(Alignment)); }
    };
    std::unique_ptr<unsigned char[], Release> storage;
    bool threaded = false;
    size_t used = 0, announced = 0;
    std::atomic<size_t> published{0}, completed{0};
    uint64_t epoch = 0;
    bool sleeping = false, stopping = false;
    std::mutex mutex;
    std::condition_variable wake;
    std::thread worker;
};

template <typename Function>
inline void Push(Function function, const void *array = nullptr, size_t bytes = 0)
{
    Recorder::Get().Push(function, array, bytes);
}

// Direct path for shapes that the renderer doesn't use.
inline void Synchronize() { Recorder::Get().Drain(); }

inline VkResult EndCommandBuffer(VkCommandBuffer c)
{
    Synchronize();
    return ::vkEndCommandBuffer(c);
}

inline void BeginRendering(VkCommandBuffer c, const VkRenderingInfo *info)
{
    if (info->pNext || info->colorAttachmentCount > 1 || info->pStencilAttachment) {
        Synchronize();
        ::vkCmdBeginRendering(c, info);
        return;
    }
    VkRenderingAttachmentInfo color{}, depth{};
    if (info->colorAttachmentCount)
        color = *info->pColorAttachments;
    if (info->pDepthAttachment)
        depth = *info->pDepthAttachment;
    Push([c, copy = *info, color, depth](const void *) {
        VkRenderingInfo local = copy;
        local.pColorAttachments = local.colorAttachmentCount ? &color : nullptr;
        local.pDepthAttachment = local.pDepthAttachment ? &depth : nullptr;
        ::vkCmdBeginRendering(c, &local);
    });
}
inline void EndRendering(VkCommandBuffer c) { Push([c](const void *) { ::vkCmdEndRendering(c); }); }

inline void BindDescriptorSets(VkCommandBuffer c, VkPipelineBindPoint point, VkPipelineLayout layout, uint32_t first,
                               uint32_t count, const VkDescriptorSet *sets, uint32_t offsets, const uint32_t *values)
{
    if (count != 1 || offsets > 1) {
        Synchronize();
        ::vkCmdBindDescriptorSets(c, point, layout, first, count, sets, offsets, values);
        return;
    }
    Push([c, point, layout, first, offsets, set = *sets, value = offsets ? *values : 0](const void *) {
        ::vkCmdBindDescriptorSets(c, point, layout, first, 1, &set, offsets, offsets ? &value : nullptr);
    });
}
inline void BindIndexBuffer(VkCommandBuffer c, VkBuffer buffer, VkDeviceSize offset, VkIndexType type)
{
    Push([=](const void *) { ::vkCmdBindIndexBuffer(c, buffer, offset, type); });
}
inline void BindPipeline(VkCommandBuffer c, VkPipelineBindPoint point, VkPipeline pipeline)
{
    Push([=](const void *) { ::vkCmdBindPipeline(c, point, pipeline); });
}
inline void BindVertexBuffers(VkCommandBuffer c, uint32_t first, uint32_t count, const VkBuffer *buffers,
                              const VkDeviceSize *offsets)
{
    if (count != 1) {
        Synchronize();
        ::vkCmdBindVertexBuffers(c, first, count, buffers, offsets);
        return;
    }
    Push([c, first, buffer = *buffers, offset = *offsets](const void *) {
        ::vkCmdBindVertexBuffers(c, first, 1, &buffer, &offset);
    });
}
inline void Draw(VkCommandBuffer c, uint32_t vertices, uint32_t instances, uint32_t first, uint32_t firstInstance)
{
    Push([=](const void *) { ::vkCmdDraw(c, vertices, instances, first, firstInstance); });
}
inline void DrawIndexed(VkCommandBuffer c, uint32_t indices, uint32_t instances, uint32_t first, int32_t vertex,
                        uint32_t firstInstance)
{
    Push([=](const void *) { ::vkCmdDrawIndexed(c, indices, instances, first, vertex, firstInstance); });
}
inline void PushConstants(VkCommandBuffer c, VkPipelineLayout layout, VkShaderStageFlags stages, uint32_t offset,
                          uint32_t size, const void *values)
{
    Push([=](const void *data) { ::vkCmdPushConstants(c, layout, stages, offset, size, data); }, values, size);
}
inline void SetDepthCompareOp(VkCommandBuffer c, VkCompareOp op)
{
    Push([=](const void *) { ::vkCmdSetDepthCompareOp(c, op); });
}
inline void SetDepthTestEnable(VkCommandBuffer c, VkBool32 enable)
{
    Push([=](const void *) { ::vkCmdSetDepthTestEnable(c, enable); });
}
inline void SetDepthWriteEnable(VkCommandBuffer c, VkBool32 enable)
{
    Push([=](const void *) { ::vkCmdSetDepthWriteEnable(c, enable); });
}
inline void SetScissor(VkCommandBuffer c, uint32_t first, uint32_t count, const VkRect2D *values)
{
    Push([=](const void *data) { ::vkCmdSetScissor(c, first, count, static_cast<const VkRect2D *>(data)); },
         values, count * sizeof(*values));
}
inline void SetViewport(VkCommandBuffer c, uint32_t first, uint32_t count, const VkViewport *values)
{
    Push([=](const void *data) { ::vkCmdSetViewport(c, first, count, static_cast<const VkViewport *>(data)); },
         values, count * sizeof(*values));
}
inline void ResetQueryPool(VkCommandBuffer c, VkQueryPool pool, uint32_t first, uint32_t count)
{
    Push([=](const void *) { ::vkCmdResetQueryPool(c, pool, first, count); });
}
inline void WriteTimestamp(VkCommandBuffer c, VkPipelineStageFlagBits stage, VkQueryPool pool, uint32_t query)
{
    Push([=](const void *) { ::vkCmdWriteTimestamp(c, stage, pool, query); });
}
inline void BlitImage(VkCommandBuffer c, VkImage from, VkImageLayout fromLayout, VkImage to, VkImageLayout toLayout,
                      uint32_t count, const VkImageBlit *regions, VkFilter filter)
{
    Push([=](const void *data) {
        ::vkCmdBlitImage(c, from, fromLayout, to, toLayout, count, static_cast<const VkImageBlit *>(data), filter);
    }, regions, count * sizeof(*regions));
}
inline void CopyImage(VkCommandBuffer c, VkImage from, VkImageLayout fromLayout, VkImage to, VkImageLayout toLayout,
                      uint32_t count, const VkImageCopy *regions)
{
    Push([=](const void *data) {
        ::vkCmdCopyImage(c, from, fromLayout, to, toLayout, count, static_cast<const VkImageCopy *>(data));
    }, regions, count * sizeof(*regions));
}
inline void CopyBufferToImage(VkCommandBuffer c, VkBuffer from, VkImage to, VkImageLayout layout, uint32_t count,
                              const VkBufferImageCopy *regions)
{
    Push([=](const void *data) {
        ::vkCmdCopyBufferToImage(c, from, to, layout, count, static_cast<const VkBufferImageCopy *>(data));
    }, regions, count * sizeof(*regions));
}
inline void CopyImageToBuffer(VkCommandBuffer c, VkImage from, VkImageLayout layout, VkBuffer to, uint32_t count,
                              const VkBufferImageCopy *regions)
{
    Push([=](const void *data) {
        ::vkCmdCopyImageToBuffer(c, from, layout, to, count, static_cast<const VkBufferImageCopy *>(data));
    }, regions, count * sizeof(*regions));
}
inline void ClearColorImage(VkCommandBuffer c, VkImage image, VkImageLayout layout, const VkClearColorValue *color,
                            uint32_t count, const VkImageSubresourceRange *ranges)
{
    Push([c, image, layout, value = *color, count](const void *data) {
        ::vkCmdClearColorImage(c, image, layout, &value, count, static_cast<const VkImageSubresourceRange *>(data));
    }, ranges, count * sizeof(*ranges));
}
inline void PipelineBarrier(VkCommandBuffer c, VkPipelineStageFlags from, VkPipelineStageFlags to,
                            VkDependencyFlags flags, uint32_t memoryCount, const VkMemoryBarrier *memory,
                            uint32_t bufferCount, const VkBufferMemoryBarrier *buffers, uint32_t imageCount,
                            const VkImageMemoryBarrier *images)
{
    if (bufferCount || memoryCount > 1) {
        Synchronize();
        ::vkCmdPipelineBarrier(c, from, to, flags, memoryCount, memory, bufferCount, buffers, imageCount, images);
        return;
    }
    Push([c, from, to, flags, memoryCount, value = memoryCount ? *memory : VkMemoryBarrier{}, imageCount](const void *data) {
        ::vkCmdPipelineBarrier(c, from, to, flags, memoryCount, &value, 0, nullptr, imageCount,
                               static_cast<const VkImageMemoryBarrier *>(data));
    }, images, imageCount * sizeof(*images));
}

} // namespace re3::vulkan::recorder

#define vkEndCommandBuffer ::re3::vulkan::recorder::EndCommandBuffer
#define vkCmdBeginRendering ::re3::vulkan::recorder::BeginRendering
#define vkCmdEndRendering ::re3::vulkan::recorder::EndRendering
#define vkCmdBindDescriptorSets ::re3::vulkan::recorder::BindDescriptorSets
#define vkCmdBindIndexBuffer ::re3::vulkan::recorder::BindIndexBuffer
#define vkCmdBindPipeline ::re3::vulkan::recorder::BindPipeline
#define vkCmdBindVertexBuffers ::re3::vulkan::recorder::BindVertexBuffers
#define vkCmdDraw ::re3::vulkan::recorder::Draw
#define vkCmdDrawIndexed ::re3::vulkan::recorder::DrawIndexed
#define vkCmdPushConstants ::re3::vulkan::recorder::PushConstants
#define vkCmdSetDepthCompareOp ::re3::vulkan::recorder::SetDepthCompareOp
#define vkCmdSetDepthTestEnable ::re3::vulkan::recorder::SetDepthTestEnable
#define vkCmdSetDepthWriteEnable ::re3::vulkan::recorder::SetDepthWriteEnable
#define vkCmdSetScissor ::re3::vulkan::recorder::SetScissor
#define vkCmdSetViewport ::re3::vulkan::recorder::SetViewport
#define vkCmdResetQueryPool ::re3::vulkan::recorder::ResetQueryPool
#define vkCmdWriteTimestamp ::re3::vulkan::recorder::WriteTimestamp
#define vkCmdBlitImage ::re3::vulkan::recorder::BlitImage
#define vkCmdCopyImage ::re3::vulkan::recorder::CopyImage
#define vkCmdCopyBufferToImage ::re3::vulkan::recorder::CopyBufferToImage
#define vkCmdCopyImageToBuffer ::re3::vulkan::recorder::CopyImageToBuffer
#define vkCmdClearColorImage ::re3::vulkan::recorder::ClearColorImage
#define vkCmdPipelineBarrier ::re3::vulkan::recorder::PipelineBarrier
