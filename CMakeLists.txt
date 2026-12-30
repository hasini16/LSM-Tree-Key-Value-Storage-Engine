cmake_minimum_required(VERSION 3.16)
project(FlashKV VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(FLASHKV_BUILD_TESTS "Build GoogleTest suites" ON)
option(FLASHKV_BUILD_BENCH "Build benchmark harness" ON)
option(FLASHKV_ENABLE_ASAN "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(FLASHKV_ENABLE_TSAN "Enable ThreadSanitizer" OFF)

find_package(Threads REQUIRED)

add_library(flashkv_core STATIC
    src/ds/crc32.cpp
    src/ds/bloom_filter.cpp
    src/wal/wal_record.cpp
    src/wal/wal_manager.cpp
    src/sstable/sstable_builder.cpp
    src/sstable/sstable_reader.cpp
    src/sstable/manifest.cpp
    src/compaction/size_tiered.cpp
    src/compaction/leveled.cpp
    src/db.cpp
)

target_include_directories(flashkv_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(flashkv_core PUBLIC Threads::Threads)

function(flashkv_apply_flags target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic)
        if(FLASHKV_ENABLE_ASAN AND FLASHKV_ENABLE_TSAN)
            message(FATAL_ERROR "Cannot enable both ASan and TSan simultaneously.")
        endif()
        if(FLASHKV_ENABLE_ASAN)
            target_compile_options(${target_name} PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer -g)
            target_link_options(${target_name} PUBLIC -fsanitize=address,undefined)
        elseif(FLASHKV_ENABLE_TSAN)
            target_compile_options(${target_name} PUBLIC -fsanitize=thread -fno-omit-frame-pointer -g)
            target_link_options(${target_name} PUBLIC -fsanitize=thread)
        endif()
    endif()
endfunction()

flashkv_apply_flags(flashkv_core)

add_executable(flashkv_cli src/cli/main.cpp)
target_link_libraries(flashkv_cli PRIVATE flashkv_core)
flashkv_apply_flags(flashkv_cli)

if(FLASHKV_BUILD_BENCH)
    add_executable(kv_bench bench/kv_bench.cpp)
    target_link_libraries(kv_bench PRIVATE flashkv_core)
    flashkv_apply_flags(kv_bench)
endif()

if(FLASHKV_BUILD_TESTS)
    include(FetchContent)
    FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
    )
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(googletest)

    enable_testing()

    set(FLASHKV_TESTS
        test_skip_list
        test_bloom_filter
        test_caches
        test_merge_iterator
        test_wal_recovery
        test_sstable
        test_compaction
        test_differential_fuzz
        test_concurrency
    )

    foreach(test_name IN LISTS FLASHKV_TESTS)
        add_executable(${test_name} tests/${test_name}.cpp)
        target_link_libraries(${test_name} PRIVATE flashkv_core GTest::gtest_main)
        flashkv_apply_flags(${test_name})
        add_test(NAME ${test_name} COMMAND ${test_name})
    endforeach()
endif()
