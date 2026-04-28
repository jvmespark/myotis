cmake_minimum_required(VERSION 3.16)
project(myotis CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" OR CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
  add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter
                      -Wno-missing-field-initializers)
endif()

include_directories(${CMAKE_SOURCE_DIR}/include)

file(GLOB_RECURSE MYOTIS_SOURCES
     CONFIGURE_DEPENDS
     "${CMAKE_SOURCE_DIR}/src/*.cpp")

add_library(myotis STATIC ${MYOTIS_SOURCES})
target_include_directories(myotis PUBLIC ${CMAKE_SOURCE_DIR}/include)

add_executable(myotisc tools/myotisc/main.cpp)
target_link_libraries(myotisc PRIVATE myotis)

enable_testing()
add_subdirectory(tests)
