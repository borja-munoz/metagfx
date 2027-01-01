# ============================================================================
# src/scene/CMakeLists.txt
# ============================================================================
set(SCENE_SOURCES
    BVH.cpp
    Camera.cpp
    Light.cpp
    LoopSubdivision.cpp
    Material.cpp
    MaterialTexture.cpp
    Mesh.cpp
    Model.cpp
    PlanarMirror.cpp
    Scene.cpp
    SceneBVH.cpp
    ShadowMap.cpp
    pbrt/PbrtLexer.cpp
    pbrt/PbrtParser.cpp
    pbrt/PbrtLoader.cpp
)

set(SCENE_HEADERS
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/BVH.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/Camera.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/Light.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/LoopSubdivision.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/Material.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/MaterialTexture.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/Mesh.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/Model.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/PlanarMirror.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/Scene.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/SceneBVH.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/ShadowMap.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/pbrt/PbrtLexer.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/pbrt/PbrtParser.h
    ${CMAKE_SOURCE_DIR}/include/metagfx/scene/pbrt/PbrtLoader.h
)

add_library(metagfx_scene STATIC ${SCENE_SOURCES} ${SCENE_HEADERS})

target_include_directories(metagfx_scene
    PUBLIC
        ${CMAKE_SOURCE_DIR}/include
)

target_link_libraries(metagfx_scene
    PUBLIC
        metagfx_core
        metagfx_utils
        glm
        SDL3::SDL3
        assimp
        meshoptimizer
)