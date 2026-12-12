cmake_minimum_required(VERSION 3.16)
project(re3_vulkan_display_check LANGUAGES CXX)

find_package(SDL2 CONFIG REQUIRED)
find_package(Vulkan REQUIRED)

add_executable(re3-vulkan-display-check DisplayCheck.cpp Panel.cpp Immediate.cpp Texture.cpp)
target_compile_features(re3-vulkan-display-check PRIVATE cxx_std_17)
target_link_libraries(re3-vulkan-display-check PRIVATE Vulkan::Vulkan)
if(TARGET SDL2::SDL2)
    target_link_libraries(re3-vulkan-display-check PRIVATE SDL2::SDL2)
else()
    foreach(directory IN LISTS SDL2_INCLUDE_DIRS)
        if(CMAKE_SYSROOT AND EXISTS "${CMAKE_SYSROOT}${directory}")
            set(directory "${CMAKE_SYSROOT}${directory}")
        endif()
        target_include_directories(re3-vulkan-display-check PRIVATE "${directory}")
    endforeach()
    target_link_libraries(re3-vulkan-display-check PRIVATE ${SDL2_LIBRARIES})
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_program(GLSLANG_VALIDATOR glslangValidator)
if(NOT GLSLANG_VALIDATOR)
    message(FATAL_ERROR "glslangValidator is required to compile the librw shaders")
endif()
set(shader_dir "${CMAKE_CURRENT_SOURCE_DIR}/../../../vendor/librw/src/gl/shaders")
set(translator "${CMAKE_CURRENT_SOURCE_DIR}/translate_librw_shaders.py")
foreach(variant IN ITEMS im2d im3d)
    set(variant_outputs "${CMAKE_CURRENT_BINARY_DIR}/${variant}.vert.spv"
        "${CMAKE_CURRENT_BINARY_DIR}/${variant}.frag.spv")
    list(APPEND shader_outputs ${variant_outputs})
    add_custom_command(OUTPUT ${variant_outputs}
        COMMAND "${Python3_EXECUTABLE}" "${translator}" "${shader_dir}" "${CMAKE_CURRENT_BINARY_DIR}"
            --compiler "${GLSLANG_VALIDATOR}" --variant "${variant}"
        DEPENDS "${translator}" "${shader_dir}/header.vert" "${shader_dir}/header.frag"
            "${shader_dir}/${variant}.vert" "${shader_dir}/simple.frag"
        VERBATIM)
endforeach()
add_custom_target(re3-vulkan-display-shaders DEPENDS ${shader_outputs})
add_dependencies(re3-vulkan-display-check re3-vulkan-display-shaders)
