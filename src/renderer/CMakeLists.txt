# ============================================================================
# src/renderer/CMakeLists.txt
# ============================================================================
set(RENDERER_SOURCES
    BufferUpload.cpp
    BufferUpload.h
    Renderer.cpp
    RasterizationRenderer.cpp
    RayTracingCheck.cpp
    RayTracingMaterials.cpp
    RayTracingScene.cpp
    RayTracingView.cpp
    TexturePages.cpp
)

set(RENDERER_HEADERS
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

target_link_libraries(metagfx_renderer
    PUBLIC
        metagfx_core
        metagfx_rhi
        metagfx_scene
)
