cmake_minimum_required(VERSION 3.5)

project(color_grading_data_generator LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(color_grading_data_generator main.cpp)
target_include_directories(color_grading_data_generator PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../../../code/third_party/glm)
