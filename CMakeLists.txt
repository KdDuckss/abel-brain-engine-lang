cmake_minimum_required(VERSION 3.16)
project(ABEL VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(abel_tts src/tts.cpp)
target_include_directories(abel_tts PUBLIC include)
target_compile_options(abel_tts PRIVATE -Wall -Wextra -Wpedantic)

add_executable(abel src/main.cpp)
target_link_libraries(abel PRIVATE abel_tts)

include(CTest)
if(BUILD_TESTING)
    add_executable(abel_tests tests/tts_tests.cpp)
    target_link_libraries(abel_tests PRIVATE abel_tts)
    add_test(NAME abel_tests COMMAND abel_tests)
endif()
