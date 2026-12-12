#pragma once

#ifdef RE3_NATIVE_VULKAN
namespace rw { struct Camera; }
namespace re3::vulkan {
class Panel;
struct NativeWorldProbeStats {
    unsigned meshDraws = 0;
    unsigned texturedDraws = 0;
    unsigned skinnedDraws = 0;
    unsigned vehicleDraws = 0;
};
bool OpenNativeWorld(Panel &panel);
void CloseNativeWorld();
void BeginNativeWorldFrame();
void SetNativeWorldCamera(rw::Camera *camera);
NativeWorldProbeStats GetNativeWorldProbeStats();
}
#endif
