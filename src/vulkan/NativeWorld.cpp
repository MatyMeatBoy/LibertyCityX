#include "NativeWorld.h"

#ifdef RE3_NATIVE_VULKAN
#include "common.h"
#include "Lights.h"
#include "custompipes.h"
#include "NativeRaster.h"
#include "Panel.h"
#include "Texture.h"
#include "WorldPipeline.h"
#include "WorldUniformBuffer.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <tuple>
#include <unordered_map>

namespace re3::vulkan {
namespace {

constexpr uint32_t DrawCapacity = 8192;
constexpr VkDeviceSize MeshCapacity = 32 * 1024 * 1024;
enum Shader { Default, LocalLights, Vehicle, ShaderCount };

struct MeshDraw {
    VkDeviceSize indexOffset;
    uint32_t count;
    rw::Material *material;
    bool alpha;
};

struct GeometryDraw {
    VkDeviceSize vertexOffset;
    std::vector<MeshDraw> meshes;
};

using ImageBinding = std::pair<VkImageView, VkSampler>;

struct NativeWorld {
    explicit NativeWorld(Panel &panel) : panel(panel) {}
    ~NativeWorld();
    bool Open();
    void BeginFrame();
    void Draw(rw::Atomic &atomic);
    bool UploadGeometry(rw::Geometry &geometry, GeometryDraw &output);
    VkDescriptorSet Descriptor(const VkDescriptorImageInfo &base, const VkDescriptorImageInfo &effect);
    VkPipeline Pipeline(Shader shader, const WorldPipelineState &state);

    Panel &panel;
    rw::Camera *camera = nullptr;
    WorldUniformBuffer uniforms;
    Texture white;
    VkDescriptorSetLayout setLayout{};
    VkDescriptorPool pool{};
    VkPipelineLayout layout{};
    VkPipelineCache cache{};
    VkShaderModule shaders[ShaderCount][2]{};
    VkBuffer meshBuffer{};
    VkDeviceMemory meshMemory{};
    unsigned char *meshData = nullptr;
    VkDeviceSize usedMeshBytes = 0;
    std::unordered_map<rw::Geometry *, GeometryDraw> geometryThisFrame;
    std::map<std::pair<ImageBinding, ImageBinding>, VkDescriptorSet> descriptors;
    std::map<std::tuple<Shader, VkPrimitiveTopology, VkCullModeFlags, bool, bool, bool, VkBlendFactor, VkBlendFactor>,
             VkPipeline> pipelines;
};

std::unique_ptr<NativeWorld> world;

std::array<float, 4> Color(const rw::RGBA &color)
{
    constexpr float byte = 1.0f / 255.0f;
    return {color.red * byte, color.green * byte, color.blue * byte, color.alpha * byte};
}

std::array<float, 4> Color(const rw::RGBAf &color)
{
    return {color.red, color.green, color.blue, color.alpha};
}

std::array<float, 4> Vector(const rw::V3d &xyz, float w = 0.0f)
{
    return {xyz.x, xyz.y, xyz.z, w};
}

std::array<float, 16> Matrix(const rw::Matrix &mat, float x = 1.0f)
{
    return {x * mat.right.x, mat.right.y, mat.right.z, 0.0f,
            x * mat.up.x, mat.up.y, mat.up.z, 0.0f,
            x * mat.at.x, mat.at.y, mat.at.z, 0.0f,
            x * mat.pos.x, mat.pos.y, mat.pos.z, 1.0f};
}

void CameraUniforms(WorldUniforms &out, rw::Camera &camera)
{
    rw::Matrix inverse;
    rw::Matrix::invert(&inverse, camera.getFrame()->getLTM());
    out.view = Matrix(inverse, -1.0f);
    auto &projection = out.projection;
    projection[0] = 1.0f / camera.viewWindow.x;
    projection[5] = 1.0f / camera.viewWindow.y;
    projection[8] = camera.viewOffset.x * projection[0];
    projection[9] = camera.viewOffset.y * projection[5];
    projection[12] = -projection[8];
    projection[13] = -projection[9];
    const float depth = 1.0f / (camera.farPlane - camera.nearPlane);
    if (camera.projection == rw::Camera::PERSPECTIVE) {
        projection[10] = (camera.farPlane + camera.nearPlane) * depth;
        projection[11] = 1.0f;
        projection[14] = -2.0f * camera.nearPlane * camera.farPlane * depth;
    } else {
        projection[10] = 2.0f * depth;
        projection[14] = -(camera.farPlane + camera.nearPlane) * depth;
        projection[15] = 1.0f;
    }
    out.SetFog(rw::GetRenderState(rw::FOGENABLE), camera.fogPlane, camera.farPlane);
    const auto fog = rw::GetRenderState(rw::FOGCOLOR);
    out.fogColor = Color(rw::RGBA{uint8_t(fog), uint8_t(fog >> 8), uint8_t(fog >> 16), uint8_t(fog >> 24)});
}

bool LightUniforms(WorldUniforms &out, rw::Atomic &atomic)
{
    if (!rw::engine->currentWorld || !(atomic.geometry->flags & rw::Geometry::LIGHT))
        return false;
    rw::Light *directionals[8]{}, *locals[8]{};
    rw::WorldLights lighting{0, {}, 8, directionals, 8, locals};
    rw::engine->currentWorld->enumerateLights(&atomic, &lighting);
    out.ambient = Color(lighting.ambient);
    if (!(atomic.geometry->flags & rw::Geometry::NORMALS))
        return false;
    size_t count = 0;
    for (int i = 0; i < lighting.numDirectionals && count < out.lightParams.size(); ++i, ++count) {
        auto &light = *directionals[i];
        out.lightParams[count][0] = 1.0f;
        out.lightDirection[count] = Vector(light.getFrame()->getLTM()->at);
        out.lightColor[count] = Color(light.color);
    }
    bool hasLocal = false;
    for (int i = 0; i < lighting.numLocals && count < out.lightParams.size(); ++i) {
        auto &light = *locals[i];
        const auto type = light.getType();
        if (type != rw::Light::POINT && type != rw::Light::SPOT && type != rw::Light::SOFTSPOT)
            continue;
        const auto &matrix = *light.getFrame()->getLTM();
        out.lightParams[count] = {type == rw::Light::POINT ? 2.0f : 3.0f, light.radius,
                                  light.minusCosAngle, type == rw::Light::SOFTSPOT ? 0.0f : 1.0f};
        out.lightPosition[count] = Vector(matrix.pos);
        out.lightDirection[count] = Vector(matrix.at);
        out.lightColor[count++] = Color(light.color);
        hasLocal = true;
    }
    return hasLocal;
}

VkBlendFactor Blend(uint32_t state, VkBlendFactor fallback)
{
    static constexpr VkBlendFactor factors[] = {
        VK_BLEND_FACTOR_ZERO, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_SRC_COLOR, VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR,
        VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, VK_BLEND_FACTOR_DST_ALPHA,
        VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA, VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR,
        VK_BLEND_FACTOR_SRC_ALPHA_SATURATE
    };
    return state >= rw::BLENDZERO && state <= rw::BLENDSRCALPHASAT ? factors[state - rw::BLENDZERO] : fallback;
}

WorldAlphaTest AlphaTest(uint32_t state)
{
    switch (state) {
    case rw::ALPHAGREATEREQUAL: return WorldAlphaTest::GreaterEqual;
    case rw::ALPHALESS: return WorldAlphaTest::Less;
    default: return WorldAlphaTest::Always;
    }
}

VkShaderModule LoadModule(VkDevice device, const std::string &filename)
{
    std::ifstream file(filename, std::ios::binary | std::ios::ate);
    const auto size = file.tellg();
    if (size <= 0 || size % sizeof(uint32_t))
        return VK_NULL_HANDLE;
    std::vector<uint32_t> data(size / sizeof(uint32_t));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(data.data()), size))
        return VK_NULL_HANDLE;
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = size;
    info.pCode = data.data();
    VkShaderModule module{};
    if (vkCreateShaderModule(device, &info, nullptr, &module) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return module;
}

bool NativeWorld::Open()
{
    const auto device = panel.Device();
    const auto physical = panel.PhysicalDevice();
    if (uniforms.Open(physical, device, DrawCapacity, sizeof(VehicleUniforms)) != VK_SUCCESS ||
        CreateWorldSetLayout(device, 2, &setLayout) != VK_SUCCESS)
        return false;
    const VkDescriptorPoolSize sizes[] = {
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, DrawCapacity},
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, DrawCapacity * 2}
    };
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = DrawCapacity;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = sizes;
    VkPipelineLayoutCreateInfo layoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &setLayout;
    VkPipelineCacheCreateInfo cacheInfo{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    if (vkCreateDescriptorPool(device, &poolInfo, nullptr, &pool) != VK_SUCCESS ||
        vkCreatePipelineLayout(device, &layoutInfo, nullptr, &layout) != VK_SUCCESS ||
        vkCreatePipelineCache(device, &cacheInfo, nullptr, &cache) != VK_SUCCESS)
        return false;
    const char *directory = std::getenv("RE3_VK_SHADER_DIR");
    const std::string root = directory && *directory ? directory : RE3_VK_SHADER_DIR;
    static constexpr const char *names[] = {"default", "default-local-lights", "gta3-vehicle"};
    for (size_t i = 0; i < ShaderCount; ++i) {
        shaders[i][0] = LoadModule(device, root + "/" + names[i] + ".vert.spv");
        shaders[i][1] = LoadModule(device, root + "/" + names[i] + ".frag.spv");
        if (!shaders[i][0] || !shaders[i][1])
            return false;
    }
    VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = MeshCapacity;
    bufferInfo.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (vkCreateBuffer(device, &bufferInfo, nullptr, &meshBuffer) != VK_SUCCESS)
        return false;
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, meshBuffer, &requirements);
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(physical, &memory);
    uint32_t type = 0;
    constexpr auto flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    while (type < memory.memoryTypeCount && (!(requirements.memoryTypeBits & (1u << type)) ||
           (memory.memoryTypes[type].propertyFlags & flags) != flags))
        ++type;
    if (type == memory.memoryTypeCount)
        return false;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocation.allocationSize = requirements.size;
    allocation.memoryTypeIndex = type;
    void *mapped = nullptr;
    if (vkAllocateMemory(device, &allocation, nullptr, &meshMemory) != VK_SUCCESS ||
        vkBindBufferMemory(device, meshBuffer, meshMemory, 0) != VK_SUCCESS ||
        vkMapMemory(device, meshMemory, 0, VK_WHOLE_SIZE, 0, &mapped) != VK_SUCCESS)
        return false;
    meshData = static_cast<unsigned char *>(mapped);

    VkCommandPool commandPool{};
    VkCommandPoolCreateInfo commands{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    commands.queueFamilyIndex = panel.QueueFamily();
    if (vkCreateCommandPool(device, &commands, nullptr, &commandPool) != VK_SUCCESS)
        return false;
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool = commandPool;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    VkCommandBuffer command{};
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    TextureStaging staging;
    const uint8_t pixel[] = {255, 255, 255, 255};
    TextureSource source;
    source.extent = {1, 1};
    source.levels.push_back({pixel, sizeof(pixel), 0});
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &command;
    const bool uploaded = vkAllocateCommandBuffers(device, &allocate, &command) == VK_SUCCESS &&
        vkBeginCommandBuffer(command, &begin) == VK_SUCCESS &&
        white.Upload(physical, device, command, source, staging) == VK_SUCCESS &&
        vkEndCommandBuffer(command) == VK_SUCCESS &&
        vkQueueSubmit(panel.Queue(), 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS &&
        vkQueueWaitIdle(panel.Queue()) == VK_SUCCESS;
    vkDestroyCommandPool(device, commandPool, nullptr);
    return uploaded;
}

NativeWorld::~NativeWorld()
{
    const auto device = panel.Device();
    vkDeviceWaitIdle(device);
    for (const auto &entry : pipelines)
        vkDestroyPipeline(device, entry.second, nullptr);
    for (const auto &pair : shaders)
        for (const auto module : pair)
            vkDestroyShaderModule(device, module, nullptr);
    vkDestroyPipelineCache(device, cache, nullptr);
    vkDestroyPipelineLayout(device, layout, nullptr);
    vkDestroyDescriptorPool(device, pool, nullptr);
    vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
    if (meshData)
        vkUnmapMemory(device, meshMemory);
    vkDestroyBuffer(device, meshBuffer, nullptr);
    vkFreeMemory(device, meshMemory, nullptr);
}

void NativeWorld::BeginFrame()
{
    uniforms.Reset();
    geometryThisFrame.clear();
    descriptors.clear();
    vkResetDescriptorPool(panel.Device(), pool, 0);
    usedMeshBytes = 0;
}

bool NativeWorld::UploadGeometry(rw::Geometry &geometry, GeometryDraw &output)
{
    if (geometry.flags & rw::Geometry::NATIVE || geometry.numVertices <= 0 ||
        !geometry.morphTargets || !geometry.morphTargets[0].vertices)
        return false;
    if (!geometry.meshHeader)
        geometry.buildMeshes();
    const auto &header = *geometry.meshHeader;
    const auto vertexOffset = (usedMeshBytes + 3) & ~VkDeviceSize(3);
    const auto indexOffset = vertexOffset + sizeof(WorldVertex) * geometry.numVertices;
    const auto end = indexOffset + sizeof(uint16_t) * header.totalIndices;
    if (end > MeshCapacity)
        return false;
    output.vertexOffset = vertexOffset;
    const auto &morph = geometry.morphTargets[0];
    auto *vertices = reinterpret_cast<WorldVertex *>(meshData + vertexOffset);
    for (int i = 0; i < geometry.numVertices; ++i) {
        WorldVertex value;
        std::memcpy(value.position, &morph.vertices[i], sizeof(value.position));
        if (morph.normals)
            std::memcpy(value.normal, &morph.normals[i], sizeof(value.normal));
        if (geometry.colors)
            std::memcpy(value.color, &geometry.colors[i], sizeof(value.color));
        if (geometry.numTexCoordSets > 0)
            std::memcpy(value.uv, &geometry.texCoords[0][i], sizeof(value.uv));
        if (geometry.numTexCoordSets > 1)
            std::memcpy(value.secondaryUv, &geometry.texCoords[1][i], sizeof(value.secondaryUv));
        std::memcpy(vertices + i, &value, sizeof(value));
    }
    const auto *mesh = geometry.meshHeader->getMeshes();
    auto offset = indexOffset;
    for (unsigned i = 0; i < header.numMeshes; ++i, ++mesh) {
        if (!mesh->numIndices || !mesh->indices)
            continue;
        const auto bytes = sizeof(uint16_t) * mesh->numIndices;
        if (bytes > end - offset)
            return false;
        bool alpha = false;
        for (uint32_t j = 0; j < mesh->numIndices; ++j) {
            const uint16_t index = mesh->indices[j];
            if (index >= geometry.numVertices)
                return false;
            alpha |= geometry.colors && geometry.colors[index].alpha != 255;
        }
        std::memcpy(meshData + offset, mesh->indices, bytes);
        output.meshes.push_back({offset, mesh->numIndices, mesh->material, alpha});
        offset += bytes;
    }
    usedMeshBytes = end;
    return true;
}

VkDescriptorSet NativeWorld::Descriptor(const VkDescriptorImageInfo &base, const VkDescriptorImageInfo &effect)
{
    const auto key = std::make_pair(ImageBinding{base.imageView, base.sampler},
                                    ImageBinding{effect.imageView, effect.sampler});
    auto it = descriptors.find(key);
    if (it != descriptors.end())
        return it->second;
    VkDescriptorSetAllocateInfo allocation{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocation.descriptorPool = pool;
    allocation.descriptorSetCount = 1;
    allocation.pSetLayouts = &setLayout;
    const auto device = panel.Device();
    VkDescriptorSet result{};
    if (vkAllocateDescriptorSets(device, &allocation, &result) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    auto buffer = uniforms.Descriptor();
    VkWriteDescriptorSet writes[3]{};
    for (uint32_t i = 0; i < 3; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = result;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC :
                                            VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    }
    writes[0].pBufferInfo = &buffer;
    writes[1].pImageInfo = &base;
    writes[2].pImageInfo = &effect;
    vkUpdateDescriptorSets(device, 3, writes, 0, nullptr);
    descriptors.emplace(key, result);
    return result;
}

VkPipeline NativeWorld::Pipeline(Shader shader, const WorldPipelineState &state)
{
    const auto key = std::make_tuple(shader, state.topology, state.cullMode, state.depthTest, state.depthWrite,
                                     state.blend, state.source, state.destination);
    const auto existing = pipelines.find(key);
    if (existing != pipelines.end())
        return existing->second;
    VkPipeline pipeline{};
    if (CreateWorldPipeline(panel.Device(), cache, layout, shaders[shader][0], shaders[shader][1],
                            WorldVertexInput(false), state, &pipeline) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    pipelines.emplace(key, pipeline);
    return pipeline;
}

void NativeWorld::Draw(rw::Atomic &atomic)
{
    if (!camera || !atomic.geometry || !atomic.getFrame())
        return;
    auto &geometry = *atomic.geometry;
    auto geometryIt = geometryThisFrame.find(&geometry);
    if (geometryIt == geometryThisFrame.end()) {
        GeometryDraw uploaded;
        if (!UploadGeometry(geometry, uploaded))
            return;
        geometryIt = geometryThisFrame.emplace(&geometry, std::move(uploaded)).first;
    }
    const auto &draw = geometryIt->second;
    VehicleUniforms data;
    auto &common = data.common;
    CameraUniforms(common, *camera);
    common.world = Matrix(*atomic.getFrame()->getLTM());
    Shader shader = LightUniforms(common, atomic) ? LocalLights : Default;
    auto envmap = white.Descriptor();
#if defined(EXTENDED_PIPELINES)
    if (CustomPipes::vehiclePipe && atomic.pipeline == CustomPipes::vehiclePipe &&
        CustomPipes::VehiclePipeSwitch == CustomPipes::VEHICLEPIPE_NEO) {
        shader = Vehicle;
        data.eye = Vector(camera->getFrame()->getLTM()->pos);
        const auto color = CustomPipes::SpecColor.Get();
        const auto power = CustomPipes::Power.Get();
        data.reflection = {CustomPipes::Fresnel.Get(), color.a, 0.0f, 0.0f};
        data.specularColors[0] = {color.r, color.g, color.b, 0.0f};
        if (pDirect)
            data.specularDirections[0] = Vector(pDirect->getFrame()->getLTM()->at, power);
        for (unsigned i = 0; i < 4; ++i) {
            auto *light = pExtraDirectionals[i];
            if (light && (light->getFlags() & rw::Light::LIGHTATOMICS)) {
                data.specularDirections[i + 1] = Vector(light->getFrame()->getLTM()->at, power * 2);
                data.specularColors[i + 1] = Color(light->color);
            }
        }
        bool alpha = false;
        ResolveNativeRaster(CustomPipes::EnvMapTex, envmap, alpha);
    }
#endif
    WorldPipelineState state;
    state.colorFormat = panel.Format();
    state.depthFormat = panel.DepthFormat();
    state.topology = geometry.meshHeader->flags & rw::MeshHeader::TRISTRIP ?
        VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    const auto cull = rw::GetRenderState(rw::CULLMODE);
    state.cullMode = cull == rw::CULLBACK ? VK_CULL_MODE_BACK_BIT :
                     cull == rw::CULLFRONT ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE;
    state.depthTest = rw::GetRenderState(rw::ZTESTENABLE);
    const bool depthWrite = rw::GetRenderState(rw::ZWRITEENABLE);
    state.source = shader == Vehicle ? VK_BLEND_FACTOR_ONE : Blend(rw::GetRenderState(rw::SRCBLEND), state.source);
    state.destination = Blend(rw::GetRenderState(rw::DESTBLEND), state.destination);
    const auto alphaTest = AlphaTest(rw::GetRenderState(rw::ALPHATESTFUNC));
    const auto alphaRef = rw::GetRenderState(rw::ALPHATESTREF) / 255.0f;
    const bool emulateGs = rw::GetRenderState(rw::GSALPHATEST);
    const auto gsRef = rw::GetRenderState(rw::GSALPHATESTREF) / 255.0f;
    const auto commands = panel.Commands();
    const auto extent = panel.Extent();
    const VkViewport viewport{0.0f, 0.0f, float(extent.width), float(extent.height), 0.0f, 1.0f};
    const VkRect2D scissor{{0, 0}, extent};
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &scissor);
    vkCmdBindVertexBuffers(commands, 0, 1, &meshBuffer, &draw.vertexOffset);
    for (const auto &mesh : draw.meshes) {
        if (!mesh.material)
            continue;
        const auto &material = *mesh.material;
        common.material = Color(material.color);
        const auto &surface = material.surfaceProps;
        common.surface = {surface.ambient, surface.specular, surface.diffuse, 0.0f};
#if defined(EXTENDED_PIPELINES)
        if (shader == Vehicle) {
            data.reflection[2] = surface.specular * CustomPipes::VehicleShininess;
            data.reflection[3] = surface.specular == 0.0f ? 0.0f : CustomPipes::VehicleSpecularity;
        }
#endif
        auto base = white.Descriptor();
        bool textureAlpha = false;
        ResolveNativeRaster(material.texture, base, textureAlpha);
        state.blend = mesh.alpha || textureAlpha || material.color.alpha != 255;
        const auto set = Descriptor(base, envmap);
        if (!set)
            continue;
        vkCmdBindIndexBuffer(commands, meshBuffer, mesh.indexOffset, VK_INDEX_TYPE_UINT16);
        std::array<WorldAlphaPass, 2> passes{};
        const auto count = PlanWorldAlphaPasses(emulateGs, state.blend, depthWrite,
            state.blend ? alphaTest : WorldAlphaTest::Always, alphaRef, gsRef, passes);
        for (unsigned i = 0; i < count; ++i) {
            const auto &pass = passes[i];
            common.alpha = WorldAlphaRange(pass.test, pass.reference);
            state.depthWrite = pass.depthWrite;
            const auto pipeline = Pipeline(shader, state);
            uint32_t offset{};
            if (!pipeline || !uniforms.Append(data, offset))
                continue;
            vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 1, &offset);
            vkCmdDrawIndexed(commands, mesh.count, 1, 0, 0, 0);
        }
    }
}

void DrawAtomic(rw::Atomic *atomic)
{
    if (world && atomic)
        world->Draw(*atomic);
}

} // namespace

bool OpenNativeWorld(Panel &panel)
{
    auto candidate = std::make_unique<NativeWorld>(panel);
    if (!candidate->Open()) {
        std::fprintf(stderr, "Native Vulkan world: failed to initialize material resources\n");
        return false;
    }
    world = std::move(candidate);
    rw::Atomic::setDefaultRenderOverride(DrawAtomic);
    return true;
}

void CloseNativeWorld()
{
    rw::Atomic::setDefaultRenderOverride(nullptr);
    world.reset();
}

void BeginNativeWorldFrame()
{
    if (world)
        world->BeginFrame();
}

void SetNativeWorldCamera(rw::Camera *camera)
{
    if (world)
        world->camera = camera;
}

} // namespace re3::vulkan
#endif
