# ============================================================================
# tests/CMakeLists.txt
# ============================================================================
add_executable(metagfx_tests
    main.cpp
    IntersectTests.cpp
    Test.h
)

target_include_directories(metagfx_tests PRIVATE ${CMAKE_SOURCE_DIR}/include)
target_link_libraries(metagfx_tests PRIVATE glm)

add_test(NAME metagfx_tests COMMAND metagfx_tests)
