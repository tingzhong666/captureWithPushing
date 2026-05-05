cmake_minimum_required(VERSION 3.10 FATAL_ERROR)
project(captureWithPushing LANGUAGES CXX VERSION 1.0)

set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED True)

add_subdirectory(src/application)
add_subdirectory(src/common)
add_subdirectory(src/layer)