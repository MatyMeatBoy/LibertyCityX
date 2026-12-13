find_package(Threads REQUIRED)
set(THREADS_PREFER_PTHREAD_FLAG ON)

file(GLOB_RECURSE ${PROJECT}_SOURCES "*.cpp" "*.h" "*.rc")

function(header_directories RETURN_LIST)
    file(GLOB_RECURSE ALL_SRCS *.h *.cpp *.c)
    set(RELDIRS)
    foreach(SRC ${ALL_SRCS})
        file(RELATIVE_PATH RELSRC "${CMAKE_CURRENT_SOURCE_DIR}" "${SRC}")
        get_filename_component(RELDIR "${RELSRC}" DIRECTORY)
        list(APPEND RELDIRS ${RELDIR})
    endforeach()
    list(REMOVE_DUPLICATES RELDIRS)
    set(${RETURN_LIST} ${RELDIRS} PARENT_SCOPE)
endfunction()

header_directories(${PROJECT}_INCLUDES)

configure_file("${CMAKE_CURRENT_SOURCE_DIR}/extras/GitSHA1.cpp.in" "${CMAKE_CURRENT_BINARY_DIR}/extras/GitSHA1.cpp" @ONLY)
list(APPEND ${PROJECT}_SOURCES "${CMAKE_CURRENT_BINARY_DIR}/extras/GitSHA1.cpp")

add_executable(${EXECUTABLE} WIN32
    ${${PROJECT}_SOURCES}
)

target_link_libraries(${EXECUTABLE} PRIVATE
    librw::librw
    Threads::Threads
)

target_include_directories(${EXECUTABLE}
    PRIVATE
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}>
        $<BUILD_INTERFACE:${${PROJECT}_INCLUDES}>
)

target_compile_definitions(${EXECUTABLE}
    PRIVATE
        $<IF:$<CONFIG:DEBUG>,DEBUG,NDEBUG>
        LIBRW
        CMAKE_NO_AUTOLINK
)

if(LIBRW_PLATFORM_D3D9)
    target_compile_definitions(${EXECUTABLE}
        PUBLIC
            USE_D3D9
    )
endif()

target_compile_definitions(${EXECUTABLE} PRIVATE CMAKE_BUILD)
target_compile_definitions(${EXECUTABLE} PRIVATE USE_OUR_VERSIONING)

option(RE3_VULKAN_IM2D_CAPTURE "Enable capture of GLES Im2D draws for Vulkan comparison" OFF)
if(RE3_VULKAN_IM2D_CAPTURE)
    set_property(SOURCE fakerw/fake.cpp APPEND PROPERTY COMPILE_DEFINITIONS RE3_VULKAN_IM2D_CAPTURE)
endif()
option(RE3_VULKAN_ROAD_CAPTURE "Capture one road mesh for Vulkan comparison" OFF)
if(RE3_VULKAN_ROAD_CAPTURE AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_property(SOURCE renderer/Renderer.cpp APPEND PROPERTY COMPILE_DEFINITIONS RE3_VULKAN_ROAD_CAPTURE)
endif()

option(RE3_NATIVE_VULKAN "Build the native Vulkan RenderWare device" OFF)
if(RE3_NATIVE_VULKAN)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT LIBRW_PLATFORM STREQUAL "GL3" OR
       NOT LIBRW_GL3_GFXLIB STREQUAL "SDL2")
        message(FATAL_ERROR "The native Vulkan device currently requires SDL2 on Linux")
    endif()
    if(NOT EXISTS "${RE3_LIBRW_SOURCE_DIR}/src/rwengine.h")
        message(FATAL_ERROR "The native Vulkan device requires the staged librw sources")
    endif()
    file(STRINGS "${RE3_LIBRW_SOURCE_DIR}/src/rwengine.h" vulkan_device_hook REGEX "setDeviceOverride")
    file(STRINGS "${RE3_LIBRW_SOURCE_DIR}/src/rwobjects.h" vulkan_atomic_hook REGEX "setDefaultRenderOverride")
    if(NOT vulkan_device_hook OR NOT vulkan_atomic_hook)
        message(FATAL_ERROR "Apply the native device and atomic hooks to a separate librw source stage")
    endif()
    find_package(Vulkan REQUIRED)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    find_program(RE3_GLSLANG_VALIDATOR glslangValidator)
    if(NOT RE3_GLSLANG_VALIDATOR)
        message(FATAL_ERROR "The native Vulkan device requires glslangValidator")
    endif()
    set(vulkan_dir "${PROJECT_SOURCE_DIR}/tools/r36h/vulkan")
    set(vulkan_shaders "${CMAKE_CURRENT_BINARY_DIR}/vulkan-shaders")
    set(librw_shaders "${RE3_LIBRW_SOURCE_DIR}/src/gl/shaders")
    set(game_shaders "${CMAKE_CURRENT_SOURCE_DIR}/extras/shaders")
    set(vulkan_variants im2d im3d default default-local-lights gta3-vehicle skin skin-local-lights gta3-world gta3-rim gta3-rim-skin gta3-gloss gta3-color-filter gta3-contrast gta3-drops material-envmap material-envmap-local-lights)
    foreach(variant IN ITEMS im3d default default-local-lights gta3-vehicle skin skin-local-lights gta3-world
                             gta3-rim gta3-rim-skin gta3-gloss material-envmap material-envmap-local-lights)
        list(APPEND vulkan_variants "${variant}-no-alpha-test")
    endforeach()
    set(vulkan_outputs)
    set(vulkan_args)
    foreach(variant IN LISTS vulkan_variants)
        list(APPEND vulkan_outputs "${vulkan_shaders}/${variant}.vert.spv"
            "${vulkan_shaders}/${variant}.frag.spv")
        list(APPEND vulkan_args --variant "${variant}")
    endforeach()
    add_custom_command(OUTPUT ${vulkan_outputs}
        COMMAND "${Python3_EXECUTABLE}" "${vulkan_dir}/translate_librw_shaders.py"
            "${librw_shaders}" "${vulkan_shaders}" --game-shader-dir "${game_shaders}"
            --compiler "${RE3_GLSLANG_VALIDATOR}" ${vulkan_args}
        DEPENDS "${vulkan_dir}/translate_librw_shaders.py" "${librw_shaders}/header.vert"
            "${librw_shaders}/header.frag" "${librw_shaders}/im2d.vert"
            "${librw_shaders}/im3d.vert" "${librw_shaders}/simple.frag"
            "${librw_shaders}/matfx_env.vert" "${librw_shaders}/matfx_env.frag"
            "${librw_shaders}/default.vert" "${librw_shaders}/skin.vert" "${game_shaders}/neoVehicle.vert" "${game_shaders}/neoVehicle.frag"
            "${game_shaders}/default_UV2.vert" "${game_shaders}/neoWorldIII.frag"
            "${game_shaders}/neoRim.vert" "${game_shaders}/neoRimSkin.vert"
            "${game_shaders}/neoGloss.vert" "${game_shaders}/neoGloss.frag"
            "${game_shaders}/im2d.vert" "${game_shaders}/colourfilterIII.frag" "${game_shaders}/contrast.frag"
            "${game_shaders}/im2d_UV2.vert" "${game_shaders}/screenDroplet.frag"
        VERBATIM)
    add_custom_target(re3_native_vulkan_shaders DEPENDS ${vulkan_outputs})
    add_dependencies(${EXECUTABLE} re3_native_vulkan_shaders)
    target_sources(${EXECUTABLE} PRIVATE "${vulkan_dir}/Panel.cpp" "${vulkan_dir}/Immediate.cpp"
        "${vulkan_dir}/Texture.cpp" "${vulkan_dir}/CameraRaster.cpp")
    target_include_directories(${EXECUTABLE} PRIVATE "${vulkan_dir}" "${CMAKE_CURRENT_SOURCE_DIR}/vulkan")
    target_compile_features(${EXECUTABLE} PRIVATE cxx_std_17)
    target_compile_definitions(${EXECUTABLE} PRIVATE RE3_NATIVE_VULKAN
        RE3_VK_SHADER_DIR="${vulkan_shaders}")
    target_link_options(${EXECUTABLE} PRIVATE "LINKER:--as-needed")
    target_link_libraries(${EXECUTABLE} PRIVATE Vulkan::Vulkan)
endif()

if(${PROJECT}_AUDIO STREQUAL "OAL")
    find_package(OpenAL REQUIRED)
    if(TARGET OpenAL::OpenAL)
        target_link_libraries(${EXECUTABLE} PRIVATE OpenAL::OpenAL)
    else()
        target_include_directories(${EXECUTABLE} PRIVATE ${OPENAL_INCLUDE_DIR})
        target_link_libraries(${EXECUTABLE} PRIVATE ${OPENAL_LIBRARY})
        target_compile_definitions(${EXECUTABLE} PRIVATE ${OPENAL_DEFINITIONS})
    endif()
    target_compile_definitions(${EXECUTABLE} PRIVATE AUDIO_OAL)
elseif(${PROJECT}_AUDIO STREQUAL "MSS")
    find_package(MilesSDK REQUIRED)
    target_compile_definitions(${EXECUTABLE} PRIVATE AUDIO_MSS)
    target_link_libraries(${EXECUTABLE} PRIVATE MilesSDK::MilesSDK)
endif()

find_package(mpg123 REQUIRED)
target_link_libraries(${EXECUTABLE} PRIVATE
    MPG123::libmpg123
)
if(${PROJECT}_WITH_OPUS)
    find_package(opusfile REQUIRED)
    target_link_libraries(${EXECUTABLE} PRIVATE
        opusfile::opusfile
    )
    target_compile_definitions(${EXECUTABLE} PRIVATE AUDIO_OPUS)
endif()
if(${PROJECT}_WITH_LIBSNDFILE)
    find_package(SndFile REQUIRED)
    target_link_libraries(${EXECUTABLE} PRIVATE
        SndFile::SndFile
    )
    target_compile_definitions(${EXECUTABLE} PRIVATE AUDIO_OAL_USE_SNDFILE)
endif()

target_compile_definitions(${EXECUTABLE} PRIVATE )

option(${PROJECT}_WITH_SANITIZERS "Use UB sanitizers (better crash log)" OFF)
option(${PROJECT}_WITH_ASAN "Use Address sanitizer (better crash log)" OFF)

if(${PROJECT}_WITH_SANITIZERS)
    target_compile_options(${EXECUTABLE} PUBLIC
            -fsanitize=undefined,float-divide-by-zero,integer,implicit-conversion,implicit-integer-truncation,implicit-integer-arithmetic-value-change,local-bounds,nullability
            -g3 -fno-omit-frame-pointer)
    target_link_options(${EXECUTABLE} PUBLIC -fsanitize=undefined,float-divide-by-zero,integer,implicit-conversion,implicit-integer-truncation,implicit-integer-arithmetic-value-change,local-bounds,nullability)
endif()

if(${PROJECT}_WITH_ASAN)
    target_compile_options(${EXECUTABLE} PUBLIC -fsanitize=address -g3 -fno-omit-frame-pointer)
    target_link_options(${EXECUTABLE} PUBLIC -fsanitize=address)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
    target_compile_options(${EXECUTABLE}
        PRIVATE
            "-Wall"
    )
    if (NOT LIBRW_PLATFORM_PS2)
        target_compile_options(${EXECUTABLE}
            PRIVATE
                -Wextra
                -Wdouble-promotion
                -Wpedantic
        )
    endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(${EXECUTABLE}
        PUBLIC
            /Zc:sizedDealloc-
    )
endif()

if(NINTENDO_SWITCH)
    set(${PROJECT}_C_CXX_EXTENSIONS ON)
else()
    set(${PROJECT}_C_CXX_EXTENSIONS OFF)
endif()

if(LIBRW_PLATFORM STREQUAL "GL3" AND LIBRW_GL3_GFXLIB STREQUAL "GLFW")
	include(CheckSymbolExists)
	find_package(glfw3 REQUIRED)

	set(CMAKE_REQUIRED_LIBRARIES glfw)
	set(CMAKE_REQUIRED_DEFINITIONS -DGLFW_EXPOSE_NATIVE_X11)
	check_symbol_exists(glfwGetX11Display "GLFW/glfw3.h;GLFW/glfw3native.h" GLFW_HAS_X11)
	unset(CMAKE_REQUIRED_DEFINITIONS)
	unset(CMAKE_REQUIRED_LIBRARIES)

	if (GLFW_HAS_X11)
		find_package(X11 REQUIRED)
		target_link_libraries(${EXECUTABLE} PRIVATE X11::X11)
		target_compile_definitions(${EXECUTABLE} PRIVATE GET_KEYBOARD_INPUT_FROM_X11)
	endif (GLFW_HAS_X11)
endif()

set_target_properties(${EXECUTABLE}
    PROPERTIES
        C_STANDARD 11
        C_EXTENSIONS ${${PROJECT}_C_CXX_EXTENSIONS}
        C_STANDARD_REQUIRED ON
        CXX_STANDARD 11
        CXX_EXTENSIONS ${${PROJECT}_C_CXX_EXTENSIONS}
        CXX_STANDARD_REQUIRED ON
)

if(${PROJECT}_INSTALL)
    install(
        TARGETS ${EXECUTABLE}
        EXPORT ${EXECUTABLE}-targets
        RUNTIME DESTINATION "."
    )
    if(MSVC)
        install(FILES $<TARGET_PDB_FILE:${EXECUTABLE}> DESTINATION "." OPTIONAL)
    endif()
endif()

re3_platform_target(${EXECUTABLE} INSTALL)
