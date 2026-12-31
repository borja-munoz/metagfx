# ============================================================================
# tests/CMakeLists.txt
# ============================================================================
add_executable(metagfx_tests
    main.cpp
    BVHTests.cpp
    IntersectTests.cpp
    Test.h
    TestUtils.h
    ${CMAKE_SOURCE_DIR}/src/scene/BVH.cpp  # Compiled in directly, to avoid building the whole engine
)

target_include_directories(metagfx_tests PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(metagfx_tests PRIVATE metagfx_core)

add_test(NAME metagfx_tests COMMAND metagfx_tests)
