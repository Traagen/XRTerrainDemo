cmake_minimum_required(VERSION 3.22)
project(TerrainDemo C CXX)

# Shows the terrain in a window, with the same generator, renderers and panel as the headset app.
# Use run.bat, which finds the tools and passes ANDROID_NDK. The NDK has the shader compiler and
# the Vulkan headers.
if(NOT EXISTS "${ANDROID_NDK}/shader-tools/windows-x86_64/glslc.exe")
    message(FATAL_ERROR "Set ANDROID_NDK to the folder of the Android NDK")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(SHARED ${CMAKE_CURRENT_SOURCE_DIR}/../app/src/main/cpp)
set(ASSETS ${CMAKE_CURRENT_SOURCE_DIR}/../app/src/main/assets)

include(${SHARED}/shaders.cmake)
set(GLSLC ${ANDROID_NDK}/shader-tools/windows-x86_64/glslc.exe)
compile_shaders(terrain.vert terrain.frag overlay.vert overlay.frag)

# Only the Vulkan headers, because the ones around them are Android's.
set(HEADERS ${ANDROID_NDK}/toolchains/llvm/prebuilt/windows-x86_64/sysroot/usr/include)
file(COPY ${HEADERS}/vulkan ${HEADERS}/vk_video DESTINATION ${CMAKE_CURRENT_BINARY_DIR}/include)

set(VULKAN_LIB ${CMAKE_CURRENT_BINARY_DIR}/vulkan-1.lib)
add_custom_command(OUTPUT ${VULKAN_LIB}
    COMMAND ${CMAKE_AR} /nologo /machine:x64 /def:${CMAKE_CURRENT_SOURCE_DIR}/vulkan-1.def /out:${VULKAN_LIB}
    DEPENDS vulkan-1.def)
add_custom_target(vulkan_lib DEPENDS ${VULKAN_LIB})

add_executable(TerrainDemo WIN32
    main.cpp WindowsApp.cpp ${SPV_FILES}
    ${SHARED}/Erosion.cpp ${SHARED}/GlacialErosion.cpp ${SHARED}/Hud.cpp ${SHARED}/IceFlow.cpp ${SHARED}/Landmarks.cpp ${SHARED}/OverlayRenderer.cpp ${SHARED}/RidgeGrowth.cpp ${SHARED}/RidgedNoise.cpp ${SHARED}/RiverErosion.cpp ${SHARED}/SandDunes.cpp ${SHARED}/SmoothNoise.cpp ${SHARED}/SpectralNoise.cpp ${SHARED}/Surface.cpp ${SHARED}/Terrain.cpp
    ${SHARED}/TerrainLighting.cpp ${SHARED}/TerrainRenderer.cpp ${SHARED}/VulkanContext.cpp)
add_dependencies(TerrainDemo vulkan_lib)
target_include_directories(TerrainDemo PRIVATE ${SHARED} ${SPV_DIR})
target_include_directories(TerrainDemo SYSTEM PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/include)
target_compile_definitions(TerrainDemo PRIVATE UNICODE _UNICODE VK_USE_PLATFORM_WIN32_KHR NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_compile_options(TerrainDemo PRIVATE /W4 /utf-8 /permissive-)
set_source_files_properties(${SHARED}/IceFlow.cpp ${SHARED}/TerrainLighting.cpp PROPERTIES COMPILE_OPTIONS /fp:fast)  # allows vector instructions
target_link_libraries(TerrainDemo PRIVATE ${VULKAN_LIB} user32)

foreach(ASSET ${ASSETS}/Roboto-Medium.ttf ${CMAKE_CURRENT_SOURCE_DIR}/assets/material-color.txar ${CMAKE_CURRENT_SOURCE_DIR}/assets/material-surface.txar)
    add_custom_command(TARGET TerrainDemo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ASSET} $<TARGET_FILE_DIR:TerrainDemo>)
endforeach()
