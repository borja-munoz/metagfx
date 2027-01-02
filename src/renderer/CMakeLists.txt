# ============================================================================
# src/renderer/CMakeLists.txt
# ============================================================================
set(RENDERER_SOURCES
    BufferUpload.cpp
    BufferUpload.h
    CameraRays.h
    FullscreenPipeline.cpp
    FullscreenPipeline.h
    GPUPathTracer.cpp
    GlowingTriangles.cpp
    HitSurface.cpp
    PathTracedView.cpp
    PathTracer.cpp
    SkyBuffer.cpp
    SkyBuffer.h
    SkyLight.cpp
    Renderer.cpp
    RasterizationRenderer.cpp
    RayTracingCheck.cpp
    RayTracingMaterials.cpp
    RayTracingScene.cpp
    RayTracingView.cpp
    TexturePages.cpp
)

set(RENDERER_HEADERS
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/PathTracedView.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/PathTracer.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/GPUPathTracer.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/GlowingTriangles.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/HitSurface.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/SkyLight.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/Renderer.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/RasterizationRenderer.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/RayTracingCheck.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/RayTracingMaterials.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/RayTracingScene.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/RayTracingView.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/renderer/TexturePages.h
)

add_library(metagfx_renderer STATIC ${RENDERER_SOURCES} ${RENDERER_HEADERS})

target_include_directories(metagfx_renderer
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
)

find_package(Threads REQUIRED)
target_link_libraries(metagfx_renderer
    PRIVATE
        Threads::Threads
    PUBLIC
        metagfx_core
        metagfx_rhi
        metagfx_scene
)
