#pragma once

#ifdef RE3_NATIVE_VULKAN
namespace rw { struct Camera; }
namespace re3::vulkan {
class Panel;
bool OpenNativeWorld(Panel &panel);
void CloseNativeWorld();
void BeginNativeWorldFrame();
void SetNativeWorldCamera(rw::Camera *camera);
}
#endif
