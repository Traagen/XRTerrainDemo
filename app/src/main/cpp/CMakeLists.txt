cmake_minimum_required(VERSION 3.22)
project(xrterrain C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenXR REQUIRED CONFIG)

include(shaders.cmake)
set(GLSLC ${ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}/glslc)
compile_shaders(terrain.vert terrain.frag overlay.vert overlay.frag solid.vert solid.frag occluder.vert occluder.frag)

set(GLUE ${ANDROID_NDK}/sources/android/native_app_glue)
add_library(xrterrain SHARED
    main.cpp App.cpp DepthSensor.cpp Erosion.cpp GlacialErosion.cpp HandOccluder.cpp Hud.cpp IceFlow.cpp Landmarks.cpp LiveDepth.cpp OverlayRenderer.cpp Permissions.cpp RidgeGrowth.cpp RidgedNoise.cpp RiverErosion.cpp SandDunes.cpp SceneMesh.cpp SceneMeshRenderer.cpp SmoothNoise.cpp SpectralNoise.cpp Surface.cpp SurfaceFinder.cpp Terrain.cpp TerrainLighting.cpp TerrainRenderer.cpp VulkanContext.cpp XrVulkanPlatform.cpp
    ${GLUE}/android_native_app_glue.c ${SPV_FILES})
# These do heavy per-frame work on large surfaces, so optimise them even in debug builds.
set_source_files_properties(Erosion.cpp GlacialErosion.cpp HandOccluder.cpp Landmarks.cpp LiveDepth.cpp OverlayRenderer.cpp RidgeGrowth.cpp RidgedNoise.cpp RiverErosion.cpp SandDunes.cpp TerrainRenderer.cpp SceneMesh.cpp SceneMeshRenderer.cpp SmoothNoise.cpp SpectralNoise.cpp Surface.cpp SurfaceFinder.cpp Terrain.cpp PROPERTIES COMPILE_OPTIONS -O2)
set_source_files_properties(IceFlow.cpp TerrainLighting.cpp PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math")
target_include_directories(xrterrain PRIVATE ${GLUE} ${SPV_DIR})
target_compile_options(xrterrain PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wno-missing-field-initializers>")
# NativeActivity finds this entry point by name, so keep the linker from dropping it.
target_link_options(xrterrain PRIVATE -u ANativeActivity_onCreate)
target_link_libraries(xrterrain OpenXR::openxr_loader vulkan android log)
