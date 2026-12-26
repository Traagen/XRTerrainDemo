cmake_minimum_required(VERSION 3.22)
project(xrterrain C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenXR REQUIRED CONFIG)

# Compile GLSL to SPIR-V word lists that TerrainRenderer.cpp #includes.
set(GLSLC ${ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}/glslc)
set(SPV_DIR ${CMAKE_CURRENT_BINARY_DIR}/spv)
file(MAKE_DIRECTORY ${SPV_DIR})
foreach(SHADER terrain.vert terrain.frag overlay.vert overlay.frag occluder.vert occluder.frag)
    add_custom_command(
        OUTPUT ${SPV_DIR}/${SHADER}.inc
        COMMAND ${GLSLC} --target-env=vulkan1.1 -O -mfmt=num
                ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${SHADER} -o ${SPV_DIR}/${SHADER}.inc
        DEPENDS shaders/${SHADER} shaders/depth.glsl)
    list(APPEND SPV_FILES ${SPV_DIR}/${SHADER}.inc)
endforeach()

set(GLUE ${ANDROID_NDK}/sources/android/native_app_glue)
add_library(xrterrain SHARED
    main.cpp App.cpp DepthSensor.cpp HandOccluder.cpp LiveDepth.cpp OverlayRenderer.cpp Permissions.cpp SceneMesh.cpp SceneMeshRenderer.cpp Surface.cpp SurfaceFinder.cpp Terrain.cpp TerrainRenderer.cpp VulkanContext.cpp
    ${GLUE}/android_native_app_glue.c ${SPV_FILES})
# These do heavy per-frame work on large surfaces, so optimise them even in debug builds.
set_source_files_properties(HandOccluder.cpp LiveDepth.cpp TerrainRenderer.cpp SceneMesh.cpp SceneMeshRenderer.cpp Surface.cpp SurfaceFinder.cpp Terrain.cpp PROPERTIES COMPILE_OPTIONS -O2)
target_include_directories(xrterrain PRIVATE ${GLUE} ${SPV_DIR})
target_compile_options(xrterrain PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wno-missing-field-initializers>")
# NativeActivity finds this entry point by name, so keep the linker from dropping it.
target_link_options(xrterrain PRIVATE -u ANativeActivity_onCreate)
target_link_libraries(xrterrain OpenXR::openxr_loader vulkan android log)
