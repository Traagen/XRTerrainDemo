cmake_minimum_required(VERSION 3.22)
project(xrterrain C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(OpenXR REQUIRED CONFIG)

include(shaders.cmake)
include(sources.cmake)
set(GLSLC ${ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}/glslc)
compile_shaders(terrain.vert terrain.frag overlay.vert overlay.frag solid.vert solid.frag occluder.vert occluder.frag)

set(GLUE ${ANDROID_NDK}/sources/android/native_app_glue)
add_library(xrterrain SHARED
    main.cpp App.cpp DepthSensor.cpp HandOccluder.cpp LiveDepth.cpp Permissions.cpp RailedTable.cpp RoomMesh.cpp SceneMesh.cpp SceneMeshRenderer.cpp Surface.cpp SurfaceFinder.cpp XrVulkanPlatform.cpp
    ${SHARED_SOURCES}
    ${GLUE}/android_native_app_glue.c ${SPV_FILES})
set_source_files_properties(${FAST_MATH_SOURCES} PROPERTIES COMPILE_OPTIONS "-O3;-ffast-math")
target_include_directories(xrterrain PRIVATE ${GLUE} ${SPV_DIR})
target_compile_options(xrterrain PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:-Wall;-Wextra;-Wno-missing-field-initializers>")
# There is heavy work in every frame, so optimise even debug builds.
target_compile_options(xrterrain PRIVATE "$<$<CONFIG:Debug>:-O2>")
# NativeActivity finds this entry point by name, so keep the linker from dropping it.
target_link_options(xrterrain PRIVATE -u ANativeActivity_onCreate)
target_link_libraries(xrterrain OpenXR::openxr_loader vulkan android log)
