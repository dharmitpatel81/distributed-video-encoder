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

if(BUILD_TESTING)
    add_executable(test-coordinator tests/test_coordinator.cpp)
    target_include_directories(test-coordinator PRIVATE src)
    target_compile_features(test-coordinator PRIVATE cxx_std_20)
    target_link_libraries(test-coordinator PRIVATE Threads::Threads)
    target_compile_options(test-coordinator PRIVATE -UNDEBUG)
    add_test(NAME coordinator COMMAND test-coordinator)
    set_tests_properties(coordinator PROPERTIES TIMEOUT 15)
endif()

# Local encoding remains buildable without networking dependencies. Generated
# protocol files live in the build tree, not in source control.
option(ENABLE_GRPC "Build the local gRPC client and coordinator" OFF)
if(ENABLE_GRPC)
    find_package(Protobuf REQUIRED)
    find_package(gRPC CONFIG REQUIRED)
    set(PROTO_DIR "${CMAKE_CURRENT_SOURCE_DIR}/proto")
    set(GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
    file(MAKE_DIRECTORY "${GENERATED_DIR}")
    add_custom_command(
        OUTPUT "${GENERATED_DIR}/coordinator.pb.cc"
               "${GENERATED_DIR}/coordinator.pb.h"
               "${GENERATED_DIR}/coordinator.grpc.pb.cc"
               "${GENERATED_DIR}/coordinator.grpc.pb.h"
        COMMAND protobuf::protoc
        ARGS --proto_path=${PROTO_DIR} --cpp_out=${GENERATED_DIR}
             --grpc_out=${GENERATED_DIR}
             --plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>
             "${PROTO_DIR}/coordinator.proto"
        DEPENDS "${PROTO_DIR}/coordinator.proto"
                protobuf::protoc gRPC::grpc_cpp_plugin
        VERBATIM)
    add_library(coordinator-protocol
        "${GENERATED_DIR}/coordinator.pb.cc"
        "${GENERATED_DIR}/coordinator.grpc.pb.cc")
    target_include_directories(coordinator-protocol PUBLIC "${GENERATED_DIR}")
    target_link_libraries(coordinator-protocol PUBLIC protobuf::libprotobuf gRPC::grpc++)
    target_sources(video-client PRIVATE src/rpc/rpc_client.cpp)
    target_compile_definitions(video-client PRIVATE VIDEO_ENCODER_ENABLE_GRPC)
    target_link_libraries(video-client PRIVATE coordinator-protocol)
    add_executable(video-coordinator src/rpc/coordinator_server.cpp)
    target_compile_features(video-coordinator PRIVATE cxx_std_20)
    target_link_libraries(video-coordinator PRIVATE coordinator-protocol)
    if(BUILD_TESTING)
        add_executable(test-job-service tests/test_job_service.cpp)
        target_compile_features(test-job-service PRIVATE cxx_std_20)
        target_include_directories(test-job-service PRIVATE src/rpc)
        target_link_libraries(test-job-service PRIVATE coordinator-protocol Threads::Threads)
        target_compile_options(test-job-service PRIVATE -UNDEBUG)
        add_test(NAME job-service COMMAND test-job-service)
        set_tests_properties(job-service PROPERTIES TIMEOUT 20)
        find_package(Python3 COMPONENTS Interpreter REQUIRED)
        add_test(NAME grpc-ping COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ping.py"
            $<TARGET_FILE:video-coordinator> $<TARGET_FILE:video-client>)
        set_tests_properties(grpc-ping PROPERTIES TIMEOUT 20)
    endif()
endif()
