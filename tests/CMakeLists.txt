# ============================================================================
# tests/CMakeLists.txt
# ============================================================================
add_executable(metagfx_tests
    main.cpp
    BVHTests.cpp
    IntersectTests.cpp
    SceneBVHTests.cpp
    Test.h
    TestGeometry.h
    TestUtils.h
    # Compiled in directly, to avoid building the whole engine
    ${CMAKE_SOURCE_DIR}/src/scene/BVH.cpp
    ${CMAKE_SOURCE_DIR}/src/scene/SceneBVH.cpp
)

target_include_directories(metagfx_tests PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(metagfx_tests PRIVATE metagfx_core)

add_test(NAME metagfx_tests COMMAND metagfx_tests)
