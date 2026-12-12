#include "NativeDevice.h"

#ifdef RE3_NATIVE_VULKAN
#include <rw.h>
#include "NativeRaster.h"
#include "NativeWorld.h"
#include "Panel.h"
#include "Immediate.h"

#include <algorithm>
#include <array>
#include <limits>
#include <numeric>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

namespace re3::vulkan {
namespace {

constexpr uint32_t PanelRefreshMilliHz = 59936;
constexpr unsigned ProbeFrameCount = 90;

struct DeviceContext {
    SDL_Window **gameWindow = nullptr;
    SDL_Window *window = nullptr;
    std::unique_ptr<Panel> panel;
    std::unique_ptr<Immediate> immediate;
    std::array<void *, rw::GSALPHATESTREF + 1> states{};
    std::string title;
    bool ownsSDL = false;
    bool rendering = false;
    bool failed = false;
    unsigned presented = 0;
    unsigned texturedIm2D = 0;
};

DeviceContext context;

void Fail(const char *reason)
{
    if (!context.failed)
        std::fprintf(stderr, "Native Vulkan device: %s\n", reason);
    context.failed = true;
}

void Stop()
{
    if (context.gameWindow)
        *context.gameWindow = nullptr;
    context.immediate.reset();
    if (context.panel && context.panel->Device()) {
        vkDeviceWaitIdle(context.panel->Device());
        CloseNativeWorld();
        ReleaseNativeRasters();
    }
    context.panel.reset();
    if (context.window)
        SDL_DestroyWindow(context.window);
    context.window = nullptr;
    context.rendering = false;
}

int System(rw::DeviceReq request, void *argument, rw::int32 index)
{
    switch (request) {
    case rw::DEVICEOPEN: {
        auto &parameters = *static_cast<rw::EngineOpenParams *>(argument);
        context.gameWindow = parameters.window;
        context.title = parameters.windowtitle ? parameters.windowtitle : "Grand Theft Auto III";
        context.states = {};
        context.states[rw::TEXTUREFILTER] = reinterpret_cast<void *>(rw::Texture::NEAREST);
        context.states[rw::TEXTUREADDRESSU] = reinterpret_cast<void *>(rw::Texture::WRAP);
        context.states[rw::TEXTUREADDRESSV] = reinterpret_cast<void *>(rw::Texture::WRAP);
        context.states[rw::ZTESTENABLE] = reinterpret_cast<void *>(1);
        context.states[rw::ZWRITEENABLE] = reinterpret_cast<void *>(1);
        context.states[rw::CULLMODE] = reinterpret_cast<void *>(rw::CULLNONE);
        context.states[rw::SRCBLEND] = reinterpret_cast<void *>(rw::BLENDSRCALPHA);
        context.states[rw::DESTBLEND] = reinterpret_cast<void *>(rw::BLENDINVSRCALPHA);
        context.states[rw::ALPHATESTFUNC] = reinterpret_cast<void *>(rw::ALPHAGREATEREQUAL);
        context.states[rw::ALPHATESTREF] = reinterpret_cast<void *>(10);
        context.states[rw::GSALPHATESTREF] = reinterpret_cast<void *>(128);
        context.failed = false;
        context.presented = 0;
        context.texturedIm2D = 0;
        if (SDL_InitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
            Fail(SDL_GetError());
            return 0;
        }
        context.ownsSDL = true;
        return 1;
    }
    case rw::DEVICEINIT: {
        context.window = SDL_CreateWindow(context.title.c_str(), SDL_WINDOWPOS_UNDEFINED,
            SDL_WINDOWPOS_UNDEFINED, 640, 480, SDL_WINDOW_FULLSCREEN | SDL_WINDOW_VULKAN);
        if (!context.window) {
            Fail(SDL_GetError());
            return 0;
        }
        context.panel = std::make_unique<Panel>();
        if (!context.panel->Open({640, 480}, PanelRefreshMilliHz)) {
            Fail("could not open direct display");
            Stop();
            return 0;
        }
        if (context.gameWindow)
            *context.gameWindow = context.window;
        return 1;
    }
    case rw::DEVICEFINALIZE:
        return 1;
    case rw::DEVICETERM:
        Stop();
        return 1;
    case rw::DEVICECLOSE:
        Stop();
        if (context.ownsSDL)
            SDL_QuitSubSystem(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER);
        context.ownsSDL = false;
        context.gameWindow = nullptr;
        return 1;
    case rw::DEVICEGETNUMSUBSYSTEMS:
    case rw::DEVICEGETNUMVIDEOMODES:
    case rw::DEVICEGETMAXMULTISAMPLINGLEVELS:
    case rw::DEVICEGETMULTISAMPLINGLEVELS:
        return 1;
    case rw::DEVICEGETCURRENTSUBSYSTEM:
    case rw::DEVICEGETCURRENTVIDEOMODE:
        return 0;
    case rw::DEVICESETSUBSYSTEM:
    case rw::DEVICESETVIDEOMODE:
        return index == 0;
    case rw::DEVICESETMULTISAMPLINGLEVELS:
        return index <= 1;
    case rw::DEVICEGETSUBSSYSTEMINFO:
        if (index != 0)
            return 0;
        std::snprintf(static_cast<rw::SubSystemInfo *>(argument)->name,
                      sizeof(rw::SubSystemInfo::name), "Vulkan direct display");
        return 1;
    case rw::DEVICEGETVIDEOMODEINFO:
        if (index != 0)
            return 0;
        *static_cast<rw::VideoMode *>(argument) = {640, 480, 32, rw::VIDEOMODEEXCLUSIVE};
        return 1;
    }
    return 0;
}

void ClearCamera(rw::Camera *camera, rw::RGBA *color, rw::uint32 flags)
{
    if (context.failed || !context.panel)
        return;
    if (!camera || !camera->frameBuffer || camera->frameBuffer->type != rw::Raster::CAMERA) {
        Fail("only the display camera is available in the native probe");
        return;
    }
    if (context.rendering) {
        Fail("multiple camera targets require the native raster backend");
        return;
    }
    auto &panel = *context.panel;
    if (!panel.BeginFrame()) {
        Fail("frame acquisition failed");
        return;
    }
    if (context.immediate && !context.immediate->BeginFrame())
        Fail("could not reset Im2D state for the new frame");
    BeginNativeWorldFrame();
    SetNativeWorldCamera(camera);
    if (UploadNativeRasters(panel.PhysicalDevice(), panel.Device(), panel.Commands()) != VK_SUCCESS)
        Fail("texture upload commands failed");
    VkRenderingAttachmentInfo target{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    target.imageView = panel.ColorView();
    target.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    target.loadOp = flags & rw::Camera::CLEARIMAGE ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    target.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    if (color) {
        const float normalize = 1.0f / 255.0f;
        target.clearValue.color = {{color->red * normalize, color->green * normalize,
                                    color->blue * normalize, color->alpha * normalize}};
    }
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    depth.imageView = panel.DepthView();
    depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.loadOp = flags & rw::Camera::CLEARZ ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth.clearValue.depthStencil = {1.0f, 0};
    VkRenderingInfo rendering{VK_STRUCTURE_TYPE_RENDERING_INFO};
    rendering.renderArea = {{0, 0}, panel.Extent()};
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &target;
    rendering.pDepthAttachment = &depth;
    vkCmdBeginRendering(panel.Commands(), &rendering);
    context.rendering = true;
}

void ShowRaster(rw::Raster *, rw::uint32)
{
    if (!context.rendering)
        return;
    vkCmdEndRendering(context.panel->Commands());
    context.rendering = false;
    if (!context.panel->Present())
        Fail("presentation failed");
    else
        ++context.presented;
}

void SetState(rw::int32 state, void *value)
{
    if (state == rw::TEXTUREADDRESS) {
        context.states[rw::TEXTUREADDRESSU] = value;
        context.states[rw::TEXTUREADDRESSV] = value;
    }
    if (state >= 0 && size_t(state) < context.states.size())
        context.states[size_t(state)] = value;
}

void *GetState(rw::int32 state)
{
    if (state == rw::TEXTUREADDRESS)
        return context.states[rw::TEXTUREADDRESSU] == context.states[rw::TEXTUREADDRESSV] ?
            context.states[rw::TEXTUREADDRESSU] : nullptr;
    return state >= 0 && size_t(state) < context.states.size() ? context.states[size_t(state)] : nullptr;
}

void DrawIndexed(rw::PrimitiveType primitive, void *vertices, rw::int32 vertexCount,
                 void *indices, rw::int32 indexCount)
{
    if (context.failed || !context.rendering || !context.immediate ||
        !vertices || !indices || vertexCount <= 0 || indexCount < 3 ||
        vertexCount > std::numeric_limits<uint16_t>::max()) {
        Fail("this Im2D path requires a triangle mesh in an active camera");
        return;
    }
    const auto *input = static_cast<const uint16_t *>(indices);
    if (std::any_of(input, input + indexCount, [vertexCount](uint16_t i) { return i >= vertexCount; })) {
        Fail("Im2D index exceeds its vertex range");
        return;
    }
    std::vector<uint16_t> triangles;
    if (primitive == rw::PRIMTYPETRIFAN || primitive == rw::PRIMTYPETRISTRIP) {
        triangles.reserve(size_t(indexCount - 2) * 3);
        for (rw::int32 i = 2; i < indexCount; ++i) {
            if (primitive == rw::PRIMTYPETRIFAN)
                triangles.insert(triangles.end(), {input[0], input[i - 1], input[i]});
            else if (i & 1)
                triangles.insert(triangles.end(), {input[i - 1], input[i - 2], input[i]});
            else
                triangles.insert(triangles.end(), {input[i - 2], input[i - 1], input[i]});
        }
        input = triangles.data();
        indexCount = static_cast<rw::int32>(triangles.size());
    } else if (primitive != rw::PRIMTYPETRILIST || indexCount % 3 != 0) {
        Fail("Im2D requires triangle lists, fans or strips");
        return;
    }
    static_assert(sizeof(ImmediateVertex) == sizeof(rw::gl3::Im2DVertex));
    std::vector<ImmediateVertex> gpuVertices(static_cast<size_t>(vertexCount));
    std::memcpy(gpuVertices.data(), vertices, gpuVertices.size() * sizeof(ImmediateVertex));
    context.immediate->BeginDraws(context.panel->Commands());
    auto *raster = static_cast<rw::Raster *>(GetState(rw::TEXTURERASTER));
    if (!raster) {
        if (!context.immediate->Draw(gpuVertices.data(), uint32_t(vertexCount), input, uint32_t(indexCount)))
            Fail("Im2D draw exceeded the frame buffer");
        return;
    }
    const auto filter = uint32_t(reinterpret_cast<uintptr_t>(GetState(rw::TEXTUREFILTER))) & 0xff;
    const auto addressU = uint32_t(reinterpret_cast<uintptr_t>(GetState(rw::TEXTUREADDRESSU))) & 0xf;
    const auto addressV = uint32_t(reinterpret_cast<uintptr_t>(GetState(rw::TEXTUREADDRESSV))) & 0xf;
    VkDescriptorImageInfo image{};
    bool alpha = false;
    if (!ResolveNativeRaster(raster, filter | (addressU << 8) | (addressV << 12), image, alpha) ||
        !context.immediate->DrawTextured(gpuVertices.data(), uint32_t(vertexCount), input, uint32_t(indexCount), image)) {
        Fail("could not record the textured Im2D draw");
        return;
    }
    ++context.texturedIm2D;
}

void DrawPrimitive(rw::PrimitiveType primitive, void *vertices, rw::int32 vertexCount)
{
    if (vertexCount <= 0 || vertexCount > std::numeric_limits<uint16_t>::max()) {
        Fail("Im2D vertex count exceeds its 16-bit index range");
        return;
    }
    std::vector<uint16_t> indices(static_cast<size_t>(vertexCount));
    std::iota(indices.begin(), indices.end(), uint16_t(0));
    DrawIndexed(primitive, vertices, vertexCount, indices.data(), vertexCount);
}

rw::Atomic *CreateProbeAtomic(rw::Frame *frame)
{
    auto *atomic = rw::Atomic::create();
    auto *geo = rw::Geometry::create(3, 1,
        rw::Geometry::POSITIONS | rw::Geometry::PRELIT | rw::Geometry::TEXTURED);
    auto *material = rw::Material::create();
    auto *image = rw::Image::create(2, 2, 32);
    rw::Raster *raster = nullptr;
    rw::Texture *texture = nullptr;
    if (image) {
        image->allocate();
        if (image->pixels) {
            const rw::RGBA pixels[] = {{242, 184, 53, 255}, {38, 186, 180, 255},
                                       {68, 104, 172, 255}, {250, 244, 214, 255}};
            for (int y = 0; y < 2; ++y)
                std::memcpy(image->pixels + y * image->stride, pixels + 2 * y, 2 * sizeof(rw::RGBA));
            raster = rw::Raster::createFromImage(image);
            if (raster)
                texture = rw::Texture::create(raster);
        }
        image->destroy();
    }

    if (atomic && geo && material && texture && frame) {
        const rw::V3d points[] = {{-1.5f, -0.9f, 2.0f}, {1.5f, -0.9f, 2.0f}, {0.0f, 0.7f, 2.0f}};
        const rw::TexCoords texCoords[] = {{0.0f, 1.0f}, {1.0f, 1.0f}, {0.5f, 0.0f}};
        std::copy_n(points, 3, geo->morphTargets[0].vertices);
        std::copy_n(texCoords, 3, geo->texCoords[0]);
        std::fill_n(geo->colors, 3, rw::RGBA{255, 255, 255, 255});
        material->setTexture(texture);
        const auto materialIndex = geo->matList.appendMaterial(material);
        geo->triangles[0] = {{0, 1, 2}, uint16_t(materialIndex)};
        geo->calculateBoundingSphere();
        geo->unlock();
        atomic->setGeometry(geo, 0);
        atomic->setFrame(frame);
    } else if (atomic) {
        atomic->destroy();
        atomic = nullptr;
    }
    if (geo)
        geo->destroy();
    if (material)
        material->destroy();
    if (texture)
        texture->destroy();
    else if (raster)
        raster->destroy();
    return atomic;
}

rw::Device nativeDevice = {
    -1.0f, 1.0f,
    SetNativeWorldCamera,
    [](rw::Camera *) {},
    ClearCamera,
    ShowRaster,
    [](rw::Raster *, rw::int32, rw::int32) -> rw::bool32 { Fail("raster blit is pending"); return 0; },
    SetState,
    GetState,
    [](void *, rw::int32, rw::int32, rw::int32) { Fail("Im2D lines are pending"); },
    [](void *, rw::int32, rw::int32, rw::int32, rw::int32) { Fail("Im2D triangle helper is pending"); },
    DrawPrimitive,
    DrawIndexed,
    [](void *, rw::int32, rw::Matrix *, rw::uint32) { Fail("native Im3D is pending"); },
    [](rw::PrimitiveType) {},
    [](rw::PrimitiveType, void *, rw::int32) {},
    []() {},
    System,
};

}

bool NativeDeviceActive()
{
    return context.panel && context.panel->Device();
}

int RunNativeDeviceProbe(rw::EngineOpenParams &parameters)
{
    if (!rw::Engine::init())
        return 1;
    RegisterNativeRasterPlugin();
    rw::Engine::setDeviceOverride(&nativeDevice);
    const bool opened = rw::Engine::open(&parameters);
    const bool started = opened && rw::Engine::start();
    if (started) {
        InstallNativeRasterDriver();
        if (!OpenNativeWorld(*context.panel))
            Fail("could not initialize native world pipelines");
        rw::Camera *camera = rw::Camera::create();
        rw::Frame *frame = rw::Frame::create();
        rw::Atomic *atomic = CreateProbeAtomic(frame);
        const VkExtent2D extent = context.panel->Extent();
        if (camera) {
            camera->setFrame(frame);
            camera->frameBuffer = rw::Raster::create(extent.width, extent.height, 32, rw::Raster::CAMERA);
            camera->zBuffer = rw::Raster::create(extent.width, extent.height, 0, rw::Raster::ZBUFFER);
        }
        if (!camera || !frame || !atomic || !camera->frameBuffer || !camera->zBuffer)
            Fail("could not initialize the probe camera rasters");
        context.immediate = std::make_unique<Immediate>(*context.panel);
        const char *shaderOverride = std::getenv("RE3_VK_SHADER_DIR");
        const std::string shaderDir = shaderOverride && *shaderOverride ? shaderOverride : RE3_VK_SHADER_DIR;
        if (!context.immediate->Open((shaderDir + "/im2d.vert.spv").c_str(),
                                     (shaderDir + "/im2d.frag.spv").c_str(), true, {}, false, nullptr, true))
            Fail("could not load the Im2D SPIR-V shaders");
        rw::gl3::Im2DVertex vertices[3]{};
        constexpr float x[] = {320.0f, 450.0f, 190.0f};
        constexpr float y[] = {100.0f, 360.0f, 360.0f};
        for (unsigned i = 0; i < 3; ++i) {
            vertices[i].x = x[i];
            vertices[i].y = y[i];
            vertices[i].w = 1.0f;
            vertices[i].r = 40;
            vertices[i].g = 195;
            vertices[i].b = 220;
            vertices[i].a = 255;
            vertices[i].u = i == 1 ? 1.0f : 0.0f;
            vertices[i].v = i == 0 ? 0.0f : 1.0f;
        }
        uint16_t indices[] = {0, 1, 2};
        SDL_GameController *controller = nullptr;
        for (int i = 0; i < SDL_NumJoysticks() && !controller; ++i)
            if (SDL_IsGameController(i))
                controller = SDL_GameControllerOpen(i);
        for (unsigned i = 0; i < ProbeFrameCount && !context.failed; ++i) {
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                if (event.type == SDL_QUIT)
                    Fail("probe interrupted");
                else if (event.type == SDL_CONTROLLERBUTTONDOWN)
                    std::printf("SDL controller button %u\n", unsigned(event.cbutton.button));
            }
            rw::RGBA background{uint8_t(i * 2), 38, 56, 255};
            camera->clear(&background, rw::Camera::CLEARIMAGE | rw::Camera::CLEARZ);
            camera->beginUpdate();
            if (!context.failed)
                atomic->render();
            if (!context.failed && (i & 1))
                SetState(rw::TEXTURERASTER, atomic->geometry->matList.materials[0]->texture->raster);
            rw::im2d::RenderIndexedPrimitive(rw::PRIMTYPETRILIST, vertices, 3, indices, 3);
            SetState(rw::TEXTURERASTER, nullptr);
            camera->endUpdate();
            camera->showRaster(0);
        }
        const auto counts = GetNativeWorldProbeStats();
        std::printf("Live RenderWare Vulkan draw counters: mesh=%u textured=%u im2d-textured=%u\n",
                    unsigned(counts.meshDraws), unsigned(counts.texturedDraws), context.texturedIm2D);
        if (!context.failed && (counts.meshDraws == 0 || counts.texturedDraws == 0 || context.texturedIm2D == 0))
            Fail("the final frame did not record a textured world draw");
        if (controller)
            SDL_GameControllerClose(controller);
        if (atomic)
            atomic->destroy();
        if (camera) {
            if (camera->zBuffer)
                camera->zBuffer->destroy();
            if (camera->frameBuffer)
                camera->frameBuffer->destroy();
            camera->destroy();
        }
        if (frame)
            frame->destroy();
        rw::Engine::stop();
    }
    if (opened)
        rw::Engine::close();
    rw::Engine::setDeviceOverride(nullptr);
    rw::Engine::term();
    std::printf("Live RenderWare Vulkan device presented %u frames\n", context.presented);
    return context.presented == ProbeFrameCount && !context.failed ? 0 : 1;
}

}
#endif
