cmake_minimum_required(VERSION 3.16)

project(zr_verification LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_definitions(-DPLATFORM_GLFW)

find_package(Vulkan REQUIRED)

set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../code/third_party/glfw glfw_build)

add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../code/renderer z_renderer)

set(ZR_RENDERER_INCLUDE_DIRS
    ${CMAKE_CURRENT_LIST_DIR}/../code/include/renderer
    ${CMAKE_CURRENT_LIST_DIR}/../code/include/renderer/core
    ${CMAKE_CURRENT_LIST_DIR}/../code/include/renderer/third_party
    ${CMAKE_CURRENT_LIST_DIR}/../code/include/renderer/third_party/jsoncpp
    ${CMAKE_CURRENT_LIST_DIR}/../code/third_party/vma/include
    ${CMAKE_CURRENT_LIST_DIR}/../code/third_party/glm
)

enable_testing()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(
    NAME asset_validation
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/asset_validation.py
            --repo-root ${CMAKE_CURRENT_LIST_DIR}/..
)
add_test(
    NAME no_qt_check
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_LIST_DIR}/no_qt_check.py
            --repo-root ${CMAKE_CURRENT_LIST_DIR}/..
)

add_executable(pipeline_key_tests pipeline_key_tests.cpp)
target_include_directories(pipeline_key_tests PRIVATE ${ZR_RENDERER_INCLUDE_DIRS})
target_link_libraries(pipeline_key_tests PRIVATE z_renderer)
add_test(NAME pipeline_key_tests COMMAND pipeline_key_tests)

set(ZR_TEST_ASSET_SOURCE_DIR ${CMAKE_CURRENT_BINARY_DIR}/test_assets)
file(COPY ${CMAKE_CURRENT_LIST_DIR}/../code/shaders DESTINATION ${ZR_TEST_ASSET_SOURCE_DIR})
file(COPY ${CMAKE_CURRENT_LIST_DIR}/assets/ DESTINATION ${ZR_TEST_ASSET_SOURCE_DIR})
file(TO_CMAKE_PATH "${ZR_TEST_ASSET_SOURCE_DIR}" ZR_TEST_ASSET_DIR)

add_executable(render_smoke render_smoke.cpp)
target_include_directories(render_smoke PRIVATE ${ZR_RENDERER_INCLUDE_DIRS})
target_compile_definitions(render_smoke PRIVATE ZR_TEST_ASSET_DIR="${ZR_TEST_ASSET_DIR}")
target_link_libraries(render_smoke PRIVATE z_renderer)
add_test(NAME render_smoke COMMAND render_smoke)