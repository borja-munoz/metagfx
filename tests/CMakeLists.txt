# ============================================================================
# tests/CMakeLists.txt
# ============================================================================
add_executable(metagfx_tests
    main.cpp
    BVHTests.cpp
    CameraTests.cpp
    IntersectTests.cpp
    PathTracerTests.cpp
    PathBSDFTests.cpp
    SceneBVHTests.cpp
    TexturePagesTests.cpp
    Test.h
    TestGeometry.h
    TestUtils.h
    # Compiled in directly, to avoid building the whole engine
    ${CMAKE_SOURCE_DIR}/src/renderer/GlowingTriangles.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/HitSurface.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/PathTracer.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/SkyLight.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/TexturePages.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/BVH.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/Camera.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/Light.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/Material.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/SceneBVH.cpp
)

target_include_directories(metagfx_tests PRIVATE ${CMAKE_SOURCE_DIR}/include)
find_package(Threads REQUIRED)
target_link_libraries(metagfx_tests PRIVATE metagfx_core SDL3::Headers Threads::Threads)  # Camera only uses key codes from SDL

add_test(NAME metagfx_tests COMMAND metagfx_tests)

# Needs a GPU and a display, and links every backend of the build
add_executable(metagfx_gpu_tests
    main.cpp
    ComputeTests.cpp
    GPUPathTracerTests.cpp
    GPUTest.h
    PathSceneTests.cpp
    RayTracingTests.cpp
    SurfaceTests.cpp
    TextureArrayTests.cpp
    Test.h
    TestGeometry.h
    TestScenes.h
    TestUtils.h
    # Compiled in directly, to avoid building the whole engine
    ${CMAKE_SOURCE_DIR}/src/renderer/BufferUpload.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/GPUPathTracer.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/GlowingTriangles.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/HitSurface.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/PathTracer.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/RayTracingCheck.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/RayTracingMaterials.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/RayTracingScene.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/SkyBuffer.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/SkyLight.cpp
    ${CMAKE_SOURCE_DIR}/src/renderer/TexturePages.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/BVH.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/Camera.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/Light.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/Material.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/SceneBVH.cpp
)

target_link_libraries(metagfx_gpu_tests PRIVATE metagfx_rhi SDL3::SDL3 Threads::Threads)

# Dawn is a static library that does not bring its system frameworks
if(METAGFX_USE_WEBGPU AND APPLE)
    target_link_libraries(metagfx_gpu_tests PRIVATE
        "-framework Foundation"
        "-framework QuartzCore"
        "-framework Metal"
        "-framework IOSurface"
        "-framework IOKit"
        "-framework CoreGraphics"
        objc)
endif()

add_test(NAME metagfx_gpu_tests COMMAND metagfx_gpu_tests)

# Compares screenshots of the application with tests/images, see image_tests.sh
add_executable(metagfx_compare_images CompareImages.cpp)
target_include_directories(metagfx_compare_images SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/external/stb)
