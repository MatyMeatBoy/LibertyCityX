#pragma once

#include <cstdint>

namespace re3 {
namespace vulkan {

constexpr unsigned char ImmediateCaptureMagic[] = {'R', 'E', '3', 'I', 'M', '2', 'D', 1};

struct ImmediateCaptureBatch {
    uint32_t vertices;
    uint32_t indices;
};

} // namespace vulkan
} // namespace re3
