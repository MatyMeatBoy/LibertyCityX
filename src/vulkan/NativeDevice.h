#pragma once

#ifdef RE3_NATIVE_VULKAN
namespace rw {
struct EngineOpenParams;
}

namespace re3 {
namespace vulkan {

bool NativeGameRequested();
bool ConfigureNativeDevice();
bool StartNativeGraphics();
bool NativeDeviceActive();
bool NativeDeviceFailed();
void SetNativeGameplay(bool gameplay);
int RunNativeDeviceProbe(rw::EngineOpenParams &parameters);

}
}
#endif
