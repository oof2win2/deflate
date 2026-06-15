cmake_minimum_required(VERSION 4.3.2)
project(deflate)
add_executable(${PROJECT_NAME} src/main.cpp src/utils/fnv1a.cpp src/huffman/huffman_tree.cpp)

# GoogleTest requires at least C++17
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)
FetchContent_Declare(
  googletest
  # pin to v1.17.0, latest right now
  URL https://github.com/google/googletest/archive/52eb8108c5bdec04579160ae17225d66034bd723.zip
)
# For Windows: Prevent overriding the parent project's compiler/linker settings
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)


enable_testing()

find_package(ZLIB REQUIRED)

add_executable(
  tests
  src/utils/fnv1a.cpp
  src/bitops/bitops_test.cpp
  src/utils/circular_arr_test.cpp
  src/lz77/compress_test.cpp
  src/lz77/decompress_test.cpp
  src/huffman/huffman_tree.cpp
  src/huffman/huffman_tree_test.cpp
  src/huffman/encode_test.cpp
  src/huffman/decode_test.cpp
  src/zlib/container_test.cpp
)
target_link_libraries(
  tests
  GTest::gtest_main
  ZLIB::ZLIB
)

include(GoogleTest)
gtest_discover_tests(tests)
