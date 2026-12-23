cmake_minimum_required(VERSION 3.16)

project(distributed_video_encoder VERSION 0.1.0 LANGUAGES CXX)

add_executable(video-client src/main.cpp)
target_compile_features(video-client PRIVATE cxx_std_20)
set_target_properties(video-client PROPERTIES CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(video-client PRIVATE -Wall -Wextra -Wpedantic)
endif()
