cmake_minimum_required(VERSION 3.16)

project(distributed_video_encoder VERSION 0.1.0 LANGUAGES CXX)

find_package(Threads REQUIRED)

add_executable(video-client src/main.cpp)
target_link_libraries(video-client PRIVATE Threads::Threads)
target_compile_features(video-client PRIVATE cxx_std_20)
set_target_properties(video-client PROPERTIES CXX_EXTENSIONS OFF)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(video-client PRIVATE -Wall -Wextra -Wpedantic)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(test-chunk-workers tests/test_chunk_workers.cpp)
    target_include_directories(test-chunk-workers PRIVATE src)
    target_compile_features(test-chunk-workers PRIVATE cxx_std_20)
    target_link_libraries(test-chunk-workers PRIVATE Threads::Threads)
    target_compile_options(test-chunk-workers PRIVATE -UNDEBUG)
    add_test(NAME chunk-workers COMMAND test-chunk-workers)
    set_tests_properties(chunk-workers PROPERTIES TIMEOUT 15)
endif()
