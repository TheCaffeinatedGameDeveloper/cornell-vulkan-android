cmake_minimum_required(VERSION 3.22.1)
project(cornell_vulkan LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(cornell_vulkan SHARED
    logger.cpp
    sbvh_builder.cpp
    scene_io.cpp
    vulkan_engine.cpp
    jni_bridge.cpp
)

target_include_directories(cornell_vulkan PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(cornell_vulkan PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter)

find_library(vulkan-lib vulkan)
find_library(android-lib android)
find_library(log-lib log)

target_link_libraries(cornell_vulkan
    ${vulkan-lib}
    ${android-lib}
    ${log-lib}
)
