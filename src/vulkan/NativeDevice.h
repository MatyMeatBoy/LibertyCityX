#pragma once

#ifdef RE3_NATIVE_VULKAN
namespace rw {
struct EngineOpenParams;
}

namespace re3 {
namespace vulkan {

bool NativeDeviceActive();
int RunNativeDeviceProbe(rw::EngineOpenParams &parameters);

}
}
#endif
