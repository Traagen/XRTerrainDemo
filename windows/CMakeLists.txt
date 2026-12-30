cmake_minimum_required(VERSION 3.22)
project(TerrainDemo CXX)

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
include(${SHARED}/sources.cmake)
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
    main.cpp WindowsApp.cpp ${SPV_FILES} ${SHARED_SOURCES})
add_dependencies(TerrainDemo vulkan_lib)
target_include_directories(TerrainDemo PRIVATE ${SHARED} ${SPV_DIR})
target_include_directories(TerrainDemo SYSTEM PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/include)
target_compile_definitions(TerrainDemo PRIVATE UNICODE _UNICODE VK_USE_PLATFORM_WIN32_KHR NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
target_compile_options(TerrainDemo PRIVATE /W4 /utf-8 /permissive-)
set_source_files_properties(${FAST_MATH_SOURCES} PROPERTIES COMPILE_OPTIONS /fp:fast)
target_link_libraries(TerrainDemo PRIVATE ${VULKAN_LIB} user32)

foreach(ASSET ${ASSETS}/Roboto-Medium.ttf ${CMAKE_CURRENT_SOURCE_DIR}/assets/material-color.txar ${CMAKE_CURRENT_SOURCE_DIR}/assets/material-surface.txar)
    add_custom_command(TARGET TerrainDemo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${ASSET} $<TARGET_FILE_DIR:TerrainDemo>)
endforeach()

# "run.bat test" builds and runs this.
add_executable(TerrainTests EXCLUDE_FROM_ALL ${CMAKE_CURRENT_SOURCE_DIR}/../tests/TerrainTests.cpp ${TERRAIN_SOURCES})
target_include_directories(TerrainTests PRIVATE ${SHARED})
target_compile_definitions(TerrainTests PRIVATE NOMINMAX)
target_compile_options(TerrainTests PRIVATE /W4 /utf-8 /permissive-)

# So does this. With files that the headset recorded, it shows what it finds in those instead.
add_executable(SurfaceTests EXCLUDE_FROM_ALL ${CMAKE_CURRENT_SOURCE_DIR}/../tests/SurfaceTests.cpp ${CMAKE_CURRENT_SOURCE_DIR}/../tests/SimulatedRoom.cpp
    ${SHARED}/RailedTable.cpp ${SHARED}/RoomMesh.cpp ${SHARED}/Surface.cpp ${SHARED}/SurfaceFinder.cpp)
target_include_directories(SurfaceTests PRIVATE ${SHARED})
target_include_directories(SurfaceTests SYSTEM PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/include)
target_compile_definitions(SurfaceTests PRIVATE NOMINMAX _USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
target_compile_options(SurfaceTests PRIVATE /W4 /utf-8 /permissive-)
