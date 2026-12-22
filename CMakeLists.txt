cmake_minimum_required(VERSION 3.16)
project(abel_speech LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(abel_tts src/tts.cpp)
target_include_directories(abel_tts PUBLIC include)

add_executable(abel src/main.cpp)
target_link_libraries(abel PRIVATE abel_tts)

enable_testing()
add_executable(abel_tts_test tests/tts_test.cpp)
target_link_libraries(abel_tts_test PRIVATE abel_tts)
add_test(NAME abel_tts_test COMMAND abel_tts_test)

# Build native + run tests:
#   cmake -B build && cmake --build build && ctest --test-dir build --output-on-failure
#
# Build WebAssembly module (with Emscripten SDK installed):
#   em++ -std=c++20 -O3 -Iinclude src/tts.cpp src/wasm.cpp -lembind \
#     -sMODULARIZE=1 -sEXPORT_NAME=createAbelModule -o web/abel_wasm.js
