cmake_minimum_required(VERSION 3.16)

project(zr_verification LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ZR_BUILD_GPU_TESTS "Build tests that need a Vulkan device" ON)
option(ZR_BUILD_VISUAL_TESTS "Build screenshot based visual regression tests" ON)

add_definitions(-DPLATFORM_GLFW)

find_package(Vulkan REQUIRED)

set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../code/third_party/glfw glfw_build)

add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../code/renderer z_renderer)

# GoogleTest is vendored as a git submodule under code/third_party/googletest.
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../code/third_party/googletest googletest_build)

set(ZR_RENDERER_INCLUDE_DIRS
    ${CMAKE_CURRENT_LIST_DIR}/../code/include/renderer
    ${CMAKE_CURRENT_LIST_DIR}/../code/include/renderer/core
    ${CMAKE_CURRENT_LIST_DIR}/../code/include/renderer/third_party
    ${CMAKE_CURRENT_LIST_DIR}/../code/include/renderer/third_party/jsoncpp
    ${CMAKE_CURRENT_LIST_DIR}/../code/third_party/vma/include
    ${CMAKE_CURRENT_LIST_DIR}/../code/third_party/glm
)

enable_testing()

# --------------------------------------------------------------------------------------------------
# Test assets and fixtures
# --------------------------------------------------------------------------------------------------
set(ZR_TEST_ASSET_SOURCE_DIR ${CMAKE_CURRENT_BINARY_DIR}/test_assets)
file(COPY ${CMAKE_CURRENT_LIST_DIR}/../code/shaders DESTINATION ${ZR_TEST_ASSET_SOURCE_DIR})
file(COPY ${CMAKE_CURRENT_LIST_DIR}/assets/ DESTINATION ${ZR_TEST_ASSET_SOURCE_DIR})
file(COPY ${CMAKE_CURRENT_LIST_DIR}/fixtures/ DESTINATION ${ZR_TEST_ASSET_SOURCE_DIR}/fixtures)
file(TO_CMAKE_PATH "${ZR_TEST_ASSET_SOURCE_DIR}" ZR_TEST_ASSET_DIR)

add_library(zr_test_support INTERFACE)
target_include_directories(zr_test_support INTERFACE ${ZR_RENDERER_INCLUDE_DIRS})
target_compile_definitions(zr_test_support INTERFACE ZR_TEST_ASSET_DIR="${ZR_TEST_ASSET_DIR}")
target_link_libraries(zr_test_support INTERFACE z_renderer GTest::gtest)

# --------------------------------------------------------------------------------------------------
# Lint / asset checks
# --------------------------------------------------------------------------------------------------
find_package(Python3 COMPONENTS Interpreter REQUIRED)

add_test(
    NAME asset_validation
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/asset_validation.py
            --repo-root ${CMAKE_CURRENT_LIST_DIR}/..
)
set_tests_properties(asset_validation PROPERTIES LABELS lint)

add_test(
    NAME no_qt_check
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/no_qt_check.py
            --repo-root ${CMAKE_CURRENT_LIST_DIR}/..
)
set_tests_properties(no_qt_check PROPERTIES LABELS lint)

# --------------------------------------------------------------------------------------------------
# Unit tests (CPU only, no Vulkan device required)
# --------------------------------------------------------------------------------------------------
file(GLOB ZR_UNIT_TEST_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/unit/*.cpp)

if(ZR_UNIT_TEST_SOURCES)
    add_executable(zr_unit_tests ${ZR_UNIT_TEST_SOURCES})
    target_link_libraries(zr_unit_tests PRIVATE zr_test_support GTest::gtest_main)
    add_test(NAME zr_unit_tests COMMAND zr_unit_tests)
    set_tests_properties(zr_unit_tests PROPERTIES LABELS unit)
endif()

# --------------------------------------------------------------------------------------------------
# GPU integration tests
# --------------------------------------------------------------------------------------------------
if(ZR_BUILD_GPU_TESTS)
    add_executable(render_smoke render_smoke.cpp)
    target_link_libraries(render_smoke PRIVATE zr_test_support)
    add_test(NAME render_smoke COMMAND render_smoke)
    # render_smoke returns 2 when GLFW/Vulkan is unavailable so CI can skip it.
    set_tests_properties(render_smoke PROPERTIES LABELS gpu SKIP_RETURN_CODE 2)

    if(ZR_BUILD_VISUAL_TESTS)
        add_test(
            NAME visual_regression
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/visual/visual_regression.py
                    --renderer $<TARGET_FILE:render_smoke>
                    --golden ${CMAKE_CURRENT_LIST_DIR}/visual/golden/render_smoke.ppm
                    --workdir ${CMAKE_CURRENT_BINARY_DIR}/visual_out
        )
        set_tests_properties(visual_regression PROPERTIES LABELS visual SKIP_RETURN_CODE 77)
    endif()
endif()