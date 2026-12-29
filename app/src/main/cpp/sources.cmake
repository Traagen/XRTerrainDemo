# The files that several programs share.
set(TERRAIN_SOURCES Erosion.cpp GlacialErosion.cpp GrowingTerrain.cpp IceFlow.cpp Landmarks.cpp RidgeGrowth.cpp RidgedNoise.cpp RiverErosion.cpp
    SandDunes.cpp SmoothNoise.cpp SpectralNoise.cpp Terrain.cpp TerrainLighting.cpp)
set(SHARED_SOURCES ${TERRAIN_SOURCES} FrameStats.cpp Hud.cpp OverlayRenderer.cpp TerrainRenderer.cpp VulkanContext.cpp)
list(TRANSFORM TERRAIN_SOURCES PREPEND ${CMAKE_CURRENT_LIST_DIR}/)
list(TRANSFORM SHARED_SOURCES PREPEND ${CMAKE_CURRENT_LIST_DIR}/)
# These may round differently, which allows vector instructions.
set(FAST_MATH_SOURCES ${CMAKE_CURRENT_LIST_DIR}/IceFlow.cpp ${CMAKE_CURRENT_LIST_DIR}/TerrainLighting.cpp)
