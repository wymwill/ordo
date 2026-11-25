cmake_minimum_required(VERSION 3.25)
project(lob VERSION 0.1.0 DESCRIPTION "Low-latency exchange core" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(LOB_WERROR      "Treat compiler warnings as errors (ON in CI)"       OFF)
option(LOB_SANITIZE    "Enable ASan + UBSan in Debug builds"               ON)
option(LOB_NATIVE      "Tune Release builds for the host CPU"              ON)
option(LOB_BUILD_TESTS "Build unit tests"                                  ON)

include(cmake/CompilerOptions.cmake)   # defines lob::options
include(cmake/LobModule.cmake)         # defines lob_add_module()

add_subdirectory(src)
add_subdirectory(apps)

if(LOB_BUILD_TESTS)
  enable_testing()
  include(cmake/Doctest.cmake)
  add_subdirectory(tests)
endif()
