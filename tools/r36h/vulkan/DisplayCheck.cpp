#include "Panel.h"
#include "Immediate.h"
#include "ImmediateCapture.h"

#include <SDL.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Batch {
    std::vector<re3::vulkan::ImmediateVertex> vertices;
    std::vector<uint16_t> indices;
};

constexpr unsigned char CameraCaptureMagic[] = {'R', 'E', '3', 'I', 'M', '3', 'D', 1};

bool LoadCapture(const char *path, std::vector<Batch> &batches, float (&matrices)[48], bool &capturedCamera)
{
    using namespace re3::vulkan;
    std::ifstream file(path, std::ios::binary);
    char magic[sizeof(ImmediateCaptureMagic)];
    if (!file.read(magic, sizeof(magic)))
        return false;
    capturedCamera = std::memcmp(magic, CameraCaptureMagic, sizeof(magic)) == 0;
    if (capturedCamera) {
        if (!file.read(reinterpret_cast<char *>(matrices), sizeof(matrices)))
            return false;
        for (const float value : matrices)
            if (!std::isfinite(value))
                return false;
    } else if (std::memcmp(magic, ImmediateCaptureMagic, sizeof(magic)) != 0)
        return false;
    while (file.peek() != std::char_traits<char>::eof()) {
        ImmediateCaptureBatch sizes;
        if (!file.read(reinterpret_cast<char *>(&sizes), sizeof(sizes)) ||
            sizes.vertices < 3 || sizes.vertices > 10000 || sizes.indices < 3 || sizes.indices > 10000 ||
            sizes.indices % 3 || batches.size() == 4096)
            return false;
        Batch batch;
        batch.vertices.resize(sizes.vertices);
        batch.indices.resize(sizes.indices);
        if (!file.read(reinterpret_cast<char *>(batch.vertices.data()), sizeof(ImmediateVertex) * sizes.vertices) ||
            !file.read(reinterpret_cast<char *>(batch.indices.data()), sizeof(uint16_t) * sizes.indices))
            return false;
        for (auto index : batch.indices)
            if (index >= sizes.vertices)
                return false;
        batches.push_back(std::move(batch));
    }
    return !batches.empty();
}

struct TextureFile {
    std::vector<uint8_t> bytes;
    VkExtent2D extent{};
};

class DrawTimer
{
public:
    explicit DrawTimer(re3::vulkan::Panel &panel) : panel(panel)
    {
        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(panel.PhysicalDevice(), &count, nullptr);
        std::vector<VkQueueFamilyProperties> queues(count);
        vkGetPhysicalDeviceQueueFamilyProperties(panel.PhysicalDevice(), &count, queues.data());
        if (panel.QueueFamily() >= count || !queues[panel.QueueFamily()].timestampValidBits)
            return;
        const auto bits = queues[panel.QueueFamily()].timestampValidBits;
        mask = bits == 64 ? UINT64_MAX : (uint64_t(1) << bits) - 1;
        VkPhysicalDeviceProperties gpu{};
        vkGetPhysicalDeviceProperties(panel.PhysicalDevice(), &gpu);
        period = gpu.limits.timestampPeriod;
        VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        info.queryType = VK_QUERY_TYPE_TIMESTAMP;
        info.queryCount = 2;
        if (vkCreateQueryPool(panel.Device(), &info, nullptr, &pool) != VK_SUCCESS)
            pool = VK_NULL_HANDLE;
    }

    ~DrawTimer()
    {
        if (pool) {
            vkDeviceWaitIdle(panel.Device());
            vkDestroyQueryPool(panel.Device(), pool, nullptr);
        }
    }

    void Start(unsigned frame)
    {
        if (!pool)
            return;
        // BeginFrame already waited for the fence from the preceding submission.
        if (frame > 10) {
            uint64_t ticks[2]{};
            if (vkGetQueryPoolResults(panel.Device(), pool, 0, 2, sizeof(ticks), ticks,
                                      sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
                samples.push_back(double((ticks[1] - ticks[0]) & mask) * period / 1'000'000.0);
        }
        vkCmdResetQueryPool(panel.Commands(), pool, 0, 2);
        vkCmdWriteTimestamp(panel.Commands(), VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool, 0);
    }

    void Finish() const
    {
        if (pool)
            vkCmdWriteTimestamp(panel.Commands(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, 1);
    }

    void Report()
    {
        if (samples.empty())
            return;
        std::sort(samples.begin(), samples.end());
        const auto pct = [&](size_t p) { return samples[(p * samples.size() + 99) / 100 - 1]; };
        std::printf("Vulkan GPU draw (%zu samples): p50 %.3f ms, p95 %.3f ms, p99 %.3f ms\n",
                    samples.size(), pct(50), pct(95), pct(99));
    }

private:
    re3::vulkan::Panel &panel;
    VkQueryPool pool = VK_NULL_HANDLE;
    uint64_t mask = 0;
    double period = 0.0;
    std::vector<double> samples;
};

bool LoadTexture(const std::string &path, TextureFile &texture)
{
    std::ifstream file(path, std::ios::binary);
    uint32_t size[2]{};
    if (!file.read(reinterpret_cast<char *>(size), sizeof(size)) ||
        !size[0] || !size[1] || uint64_t(size[0]) * size[1] > 128 * 1024)
        return false;
    texture.extent = {size[0], size[1]};
    texture.bytes.resize(size_t(size[0]) * size[1] * 4);
    return file.read(reinterpret_cast<char *>(texture.bytes.data()), texture.bytes.size()) &&
           file.peek() == std::char_traits<char>::eof();
}

bool LoadCameraTrack(const char *path, std::vector<std::array<float, 32>> &track)
{
    std::ifstream file(path, std::ios::binary);
    char header[8];
    if (!file.read(header, sizeof(header)) || std::memcmp(header, "RE3VIEW\1", sizeof(header)) != 0)
        return false;
    while (file.peek() != std::char_traits<char>::eof()) {
        if (track.size() == 130)
            return false;
        auto &projectionAndView = track.emplace_back();
        if (!file.read(reinterpret_cast<char *>(projectionAndView.data()), sizeof(projectionAndView)) ||
            !std::all_of(projectionAndView.begin(), projectionAndView.end(),
                         [](float value) { return std::isfinite(value); }))
            return false;
    }
    return track.size() >= 2;
}

bool LoadVehicleTrack(const char *path, std::vector<std::array<float, 16>> &track, uint32_t &model)
{
    std::ifstream file(path, std::ios::binary);
    char header[8];
    if (!file.read(header, sizeof(header)) || std::memcmp(header, "RE3VEHM\1", sizeof(header)) != 0 ||
        !file.read(reinterpret_cast<char *>(&model), sizeof(model)))
        return false;
    while (file.peek() != std::char_traits<char>::eof()) {
        if (track.size() == 130)
            return false;
        auto &pose = track.emplace_back();
        if (!file.read(reinterpret_cast<char *>(pose.data()), sizeof(pose)) ||
            !std::all_of(pose.begin(), pose.end(), [](float value) { return std::isfinite(value); }))
            return false;
    }
    return track.size() >= 2;
}

bool CheckDisplay(const char *vertexSpv, const char *fragmentSpv, const std::vector<Batch> &batches,
                  const float *camera)
{
    re3::vulkan::Panel panel;
    if (!panel.Open({640, 480}, 59936))
        return false;
    re3::vulkan::Immediate immediate(panel);
    DrawTimer drawTimer(panel);
    const bool checkDepth = !batches.empty() && std::getenv("RE3_VK_CHECK_DEPTH");
    const bool checkTexture = !batches.empty() && std::getenv("RE3_VK_CHECK_TEXTURE");
    const bool replaySpatial = camera || (!batches.empty() && std::getenv("RE3_VK_REPLAY_IM3D"));
    std::vector<std::array<float, 32>> cameraTrack;
    if (const char *path = std::getenv("RE3_VK_CAMERA_TRACK")) {
        if (!camera || !LoadCameraTrack(path, cameraTrack)) {
            std::fputs("A camera track requires an Im3D scene and at least two complete samples\n", stderr);
            return false;
        }
    }
    const char *vehicleMesh = std::getenv("RE3_VK_VEHICLE_MESH");
    const char *vehicleMotion = std::getenv("RE3_VK_VEHICLE_TRACK");
    std::unique_ptr<re3::vulkan::Immediate> vehicle;
    std::vector<re3::vulkan::Immediate::Range> vehicleGeometry;
    std::vector<std::array<float, 16>> vehicleTrack;
    uint32_t vehicleModel = 0;
    float vehicleCamera[48]{};
    if (vehicleMesh || vehicleMotion) {
        std::vector<Batch> parts;
        bool hasCamera = false;
        if (!camera || !vehicleMesh || !vehicleMotion ||
            !LoadCapture(vehicleMesh, parts, vehicleCamera, hasCamera) || !hasCamera ||
            !LoadVehicleTrack(vehicleMotion, vehicleTrack, vehicleModel)) {
            std::fputs("Vehicle replay requires a scene, Im3D meshes and a complete motion track\n", stderr);
            return false;
        }
        camera = vehicleCamera;
        vehicle = std::make_unique<re3::vulkan::Immediate>(panel);
        if (!vehicle->Open(vertexSpv, fragmentSpv, true, {}, true, camera))
            return false;
        for (const auto &part : parts) {
            re3::vulkan::Immediate::Range range{};
            if (!vehicle->Upload(part.vertices.data(), uint32_t(part.vertices.size()),
                                 part.indices.data(), uint32_t(part.indices.size()), range))
                return false;
            vehicleGeometry.push_back(range);
        }
    }
    constexpr uint8_t texels[] = {
        255, 255, 255, 255, 0, 255, 0, 255,
        0, 255, 0, 255, 0, 255, 0, 255,
    };
    std::vector<TextureFile> textures;
    std::vector<re3::vulkan::ImmediateTexture> sources;
    std::vector<size_t> materialSlots(batches.size(), 0);
    const char *directory = std::getenv("RE3_VK_MATERIAL_TEXTURES");
    const char *single = std::getenv("RE3_VK_TEXTURE_RGBA");
    const char *map = std::getenv("RE3_VK_MATERIAL_MAP");
    if (directory && (batches.empty() || (!map && batches.size() > 64) || checkDepth || single))
        return false;
    size_t sourceCount = directory ? batches.size() : 1;
    if (map) {
        if (!directory)
            return false;
        std::ifstream mapping(map);
        for (auto &slot : materialSlots)
            if (!(mapping >> slot) || slot >= 64) {
                std::fputs("Invalid material slot mapping\n", stderr);
                return false;
            }
        mapping >> std::ws;
        if (!mapping.eof())
            return false;
        sourceCount = *std::max_element(materialSlots.begin(), materialSlots.end()) + 1;
    } else if (directory) {
        for (size_t i = 0; i < materialSlots.size(); ++i)
            materialSlots[i] = i;
    }
    if (directory || single) {
        textures.resize(sourceCount);
        for (size_t i = 0; i < textures.size(); ++i) {
            const std::string path = directory ? std::string(directory) + "/" + std::to_string(i) + ".rgba" : single;
            if (!LoadTexture(path, textures[i])) {
                std::fprintf(stderr, "Invalid RGBA texture: %s\n", path.c_str());
                return false;
            }
            sources.push_back({textures[i].bytes.data(), textures[i].extent, true});
        }
    } else if (checkTexture)
        sources.push_back({texels, {2, 2}, false});
    if (vertexSpv && !immediate.Open(vertexSpv, fragmentSpv, checkDepth || replaySpatial,
                                    sources, replaySpatial, camera))
        return false;
    auto farBatches = checkDepth ? batches : std::vector<Batch>{};
    for (auto &batch : farBatches)
        for (auto &vertex : batch.vertices) {
            vertex.z = 0.5f;
            vertex.r = vertex.g = 0;
            vertex.b = vertex.a = 255;
        }
    std::vector<re3::vulkan::Immediate::Range> geometry;
    const std::vector<Batch> *collections[] = {&batches, &farBatches};
    for (const auto *collection : collections) {
        for (const auto &batch : *collection) {
            re3::vulkan::Immediate::Range range{};
            if (!immediate.Upload(batch.vertices.data(), uint32_t(batch.vertices.size()),
                                  batch.indices.data(), uint32_t(batch.indices.size()), range)) {
                std::fputs("Captured geometry exceeds the Vulkan buffers\n", stderr);
                return false;
            }
            geometry.push_back(range);
        }
    }
    VkCommandBuffer cachedDraws = VK_NULL_HANDLE;
    if (!vehicle && !geometry.empty() && std::getenv("RE3_VK_CACHE_DRAWS")) {
        cachedDraws = panel.AllocateSecondary();
        const auto colorFormat = panel.Format();
        VkCommandBufferInheritanceRenderingInfo rendering{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO};
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &colorFormat;
        rendering.depthAttachmentFormat = panel.DepthFormat();
        rendering.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkCommandBufferInheritanceInfo inheritance{VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO};
        inheritance.pNext = &rendering;
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        begin.flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT |
                      VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT;
        begin.pInheritanceInfo = &inheritance;
        if (!cachedDraws || vkBeginCommandBuffer(cachedDraws, &begin) != VK_SUCCESS)
            return false;
        immediate.BeginDraws(cachedDraws);
        for (size_t i = 0; i < geometry.size(); ++i)
            if (!immediate.Draw(geometry[i], directory ? materialSlots[i] : 0))
                return false;
        if (vkEndCommandBuffer(cachedDraws) != VK_SUCCESS)
            return false;
    }

    const auto extent = panel.Extent();
    VkOffset2D sample{int32_t(extent.width / 2), int32_t(extent.height / 2)};
    if (const char *requested = std::getenv("RE3_VK_SAMPLE")) {
        int x, y;
        char extra;
        if (std::sscanf(requested, "%d,%d%c", &x, &y, &extra) != 2 || x < 0 || y < 0 ||
            unsigned(x) >= extent.width || unsigned(y) >= extent.height) {
            std::fputs("RE3_VK_SAMPLE must be a pixel x,y inside the panel\n", stderr);
            return false;
        }
        sample = {x, y};
    }
    constexpr unsigned frameCount = 130;
    std::array<Uint64, frameCount> presented{};
    std::array<Uint64, frameCount> recordTicks{};
    bool sampledColor = false;
    for (unsigned frame = 0; frame < frameCount; ++frame) {
        if (!panel.BeginFrame())
            return false;
        // The preceding submission has retired, including any secondary command buffer.
        if (!cameraTrack.empty())
            immediate.SetCamera(cameraTrack[frame % cameraTrack.size()].data());
        if (vehicle) {
            if (!cameraTrack.empty())
                vehicle->SetCamera(cameraTrack[frame % cameraTrack.size()].data());
            vehicle->SetWorld(vehicleTrack[frame % vehicleTrack.size()].data());
        }
        VkRenderingAttachmentInfo color{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        color.imageView = panel.ColorView();
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color = {{0.035f, 0.085f, 0.15f, 1.0f}};
        VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
        depth.imageView = panel.DepthView();
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth.clearValue.depthStencil = {1.0f, 0};
        VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
        if (cachedDraws)
            rendering.flags = VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT;
        rendering.renderArea.extent = extent;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        rendering.pDepthAttachment = &depth;
        const Uint64 recordBegin = SDL_GetPerformanceCounter();
        drawTimer.Start(frame);
        vkCmdBeginRendering(panel.Commands(), &rendering);
        if (vertexSpv && !cachedDraws)
            immediate.BeginDraws(panel.Commands());

        const float x = float(extent.width - 96) * frame / (frameCount - 1);
        const float y = float(extent.height) / 2.0f - 48.0f;
        bool drew = true;
        if (cachedDraws) {
            vkCmdExecuteCommands(panel.Commands(), 1, &cachedDraws);
        } else if (!geometry.empty()) {
            for (size_t i = 0; i < geometry.size(); ++i)
                drew = drew && immediate.Draw(geometry[i], directory ? materialSlots[i] : 0);
        } else if (vertexSpv) {
            immediate.BeginFrame();
            const re3::vulkan::ImmediateVertex vertices[] = {
                {x + 48, y, 0, 1, 32, 230, 130, 255, 0, 0},
                {x + 96, y + 96, 0, 1, 253, 211, 81, 255, 0, 0},
                {x, y + 96, 0, 1, 58, 133, 239, 225, 0, 0},
            };
            const uint16_t indices[] = {0, 1, 2};
            drew = immediate.Draw(vertices, 3, indices, 3);
        } else {
            VkClearAttachment bar{};
            bar.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            bar.clearValue.color = {{0.23f, 0.87f, 0.50f, 1.0f}};
            VkClearRect rect{};
            rect.rect.offset = {int32_t(x), int32_t(y)};
            rect.rect.extent = {96, 96};
            rect.layerCount = 1;
            vkCmdClearAttachments(panel.Commands(), 1, &bar, 1, &rect);
        }
        if (vehicle) {
            vehicle->BeginDraws(panel.Commands());
            for (const auto &range : vehicleGeometry)
                drew = drew && vehicle->Draw(range);
        }
        vkCmdEndRendering(panel.Commands());
        drawTimer.Finish();
        recordTicks[frame] = SDL_GetPerformanceCounter() - recordBegin;
        if (!batches.empty() && frame + 1 == frameCount)
            sampledColor = immediate.SampleColor(sample);
        if (!panel.Present() || !drew)
            return false;
        presented[frame] = SDL_GetPerformanceCounter();
    }
    const double frequency = double(SDL_GetPerformanceFrequency());
    std::array<double, frameCount - 11> intervals{};
    std::array<double, frameCount - 11> recording{};
    for (unsigned frame = 10; frame + 1 < frameCount; ++frame) {
        intervals[frame - 10] = (presented[frame] - presented[frame - 1]) * 1000.0 / frequency;
        recording[frame - 10] = recordTicks[frame] * 1000.0 / frequency;
    }
    std::sort(intervals.begin(), intervals.end());
    std::sort(recording.begin(), recording.end());
    const double rate = intervals.size() * frequency / (presented[frameCount - 2] - presented[9]);
    std::printf("Vulkan display presented %u frames (%s)\n", frameCount,
                vertexSpv ? "indexed draw" : "clear");
    std::printf("Present returns after warmup: %.2f/s, p95 %.3f ms, p99 %.3f ms, max %.3f ms\n",
                rate, intervals[(95 * intervals.size() + 99) / 100 - 1],
                intervals[(99 * intervals.size() + 99) / 100 - 1], intervals.back());
    std::printf("CPU recording after warmup: p50 %.3f ms, p95 %.3f ms\n",
                recording[(50 * recording.size() + 99) / 100 - 1],
                recording[(95 * recording.size() + 99) / 100 - 1]);
    drawTimer.Report();
    if (cachedDraws)
        std::puts("Vulkan draw commands were recorded once");
    if (!cameraTrack.empty())
        std::printf("Applied a track of %zu captured game camera samples\n", cameraTrack.size());
    if (vehicle)
        std::printf("Vehicle %u: %zu mesh parts and %zu captured poses\n",
                    vehicleModel, vehicleGeometry.size(), vehicleTrack.size());
    if (!batches.empty())
        std::printf("Captured librw %s batches per frame: %zu\n",
                    replaySpatial ? "Im3D" : "Im2D", batches.size());
    if (directory)
        std::printf("Original material textures: %zu\n", textures.size());
    if (checkDepth)
        std::puts("Depth check drew the opaque blue copies after the captured geometry");
    if (checkTexture)
        std::puts("Texture check sampled the uploaded 2x2 RGBA image");
    if (sampledColor && !immediate.PrintColorSamples(sample))
        return false;
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc != 1 && argc != 3 && argc != 4) {
        std::fprintf(stderr, "Usage: %s [VERTEX_SPV FRAGMENT_SPV [IM2D_CAPTURE]]\n", argv[0]);
        return 2;
    }
    std::vector<Batch> batches;
    float matrices[48]{};
    bool capturedCamera = false;
    if (argc == 4 && !LoadCapture(argv[3], batches, matrices, capturedCamera)) {
        std::fprintf(stderr, "Invalid or empty Im2D capture: %s\n", argv[3]);
        return 2;
    }
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *window = SDL_CreateWindow("RE3 Vulkan panel check", SDL_WINDOWPOS_UNDEFINED,
        SDL_WINDOWPOS_UNDEFINED, 640, 480, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_VULKAN);
    if (!window) {
        std::fprintf(stderr, "SDL Vulkan window: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    const bool result = CheckDisplay(argc >= 3 ? argv[1] : nullptr,
                                     argc >= 3 ? argv[2] : nullptr, batches,
                                     capturedCamera ? matrices : nullptr);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return result ? 0 : 1;
}
