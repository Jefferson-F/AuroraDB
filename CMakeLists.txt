cmake_minimum_required(VERSION 3.14)
project(AuroraDB)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)

add_executable(AuroraDB main.cpp
        src/benchmark/include/DatasetGenerator.h
        src/benchmark/DatasetGenerator.cpp
        src/benchmark/include/WorkloadGenerator.h
        src/benchmark/WorkloadGenerator.cpp
        src/benchmark/include/AccessStrategy.h
        src/benchmark/AccessStrategy.cpp
        src/benchmark/include/BenchmarkRunner.h
        src/benchmark/BenchmarkRunner.cpp
        src/benchmark/include/BenchmarkSuite.h
        src/benchmark/BenchmarkSuite.cpp
        src/storage/include/PageManager.h
        src/storage/PageManager.cpp
        src/storage/include/Registro.h
        src/storage/include/Page.h
        src/storage/BufferPoolManager.cpp
        src/storage/include/BufferPoolManager.h
        src/storage/include/FullTableScan.h
        src/storage/FullTableScan.cpp
        src/storage/include/header.h
        src/cache/include/PageCache.h
        src/cache/PageCache.cpp
        src/index/include/RecordRef.h
        src/index/include/IndexHeader.h
        src/index/include/IndexPage.h
        src/index/include/IndexPageManager.h
        src/index/IndexPageManager.cpp
        src/index/include/BPlusTree.h
        src/index/BPlusTree.cpp
)

enable_testing()

FetchContent_Declare(
        googletest
        URL https://github.com/google/googletest/archive/refs/tags/v1.14.0.zip
)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(AuroraDBTests
        tests/benchmark/DatasetGeneratorTest.cpp
        tests/benchmark/WorkloadGeneratorTest.cpp
        tests/benchmark/AccessStrategyTest.cpp
        tests/benchmark/BenchmarkRunnerTest.cpp
        tests/benchmark/BenchmarkSuiteTest.cpp
        tests/cache/PageCacheTest.cpp
        tests/index/BPlusTreeInsertNavigationTest.cpp
        tests/index/IndexPageManagerPersistenceTest.cpp
        tests/storage/StoragePersistenceTest.cpp
        src/storage/include/Registro.h
        src/storage/include/Page.h
        src/storage/include/PageManager.h
        src/storage/PageManager.cpp
        src/storage/include/BufferPoolManager.h
        src/storage/BufferPoolManager.cpp
        src/storage/include/FullTableScan.h
        src/storage/FullTableScan.cpp
        src/cache/include/PageCache.h
        src/cache/PageCache.cpp
        src/index/include/RecordRef.h
        src/index/include/IndexHeader.h
        src/index/include/IndexPage.h
        src/index/include/IndexPageManager.h
        src/index/IndexPageManager.cpp
        src/index/include/BPlusTree.h
        src/index/BPlusTree.cpp
        src/benchmark/include/DatasetGenerator.h
        src/benchmark/DatasetGenerator.cpp
        src/benchmark/include/WorkloadGenerator.h
        src/benchmark/WorkloadGenerator.cpp
        src/benchmark/include/AccessStrategy.h
        src/benchmark/AccessStrategy.cpp
        src/benchmark/include/BenchmarkRunner.h
        src/benchmark/BenchmarkRunner.cpp
        src/benchmark/include/BenchmarkSuite.h
        src/benchmark/BenchmarkSuite.cpp
)

target_link_libraries(AuroraDBTests PRIVATE GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(AuroraDBTests)
