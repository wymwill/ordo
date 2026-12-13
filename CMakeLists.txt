cmake_minimum_required(VERSION 3.25)
project(lob VERSION 0.1.0 DESCRIPTION "Low-latency exchange core" LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

option(LOB_WERROR      "Treat compiler warnings as errors (ON in CI)" OFF)
option(LOB_SANITIZE    "Enable ASan + UBSan in Debug builds"          ON)
option(LOB_TSAN        "Use ThreadSanitizer instead in Debug builds"  OFF)
option(LOB_NATIVE      "Tune Release builds for the host CPU"         ON)
option(LOB_BUILD_TESTS "Build unit tests"                             ON)

# ---------------------------------------------------------------------------
# lob_options: every target links this, so all flags live in one place.
# ---------------------------------------------------------------------------
add_library(lob_options INTERFACE)
target_compile_options(lob_options INTERFACE -Wall -Wextra -Wpedantic)
if(LOB_WERROR)
  target_compile_options(lob_options INTERFACE -Werror)
endif()

# Debug: sanitizers. UB is fatal so tests fail instead of printing a warning and passing.
# ThreadSanitizer cannot be combined with ASan, so it replaces it when LOB_TSAN is on.
if(LOB_TSAN)
  target_compile_options(lob_options INTERFACE
    "$<$<CONFIG:Debug>:-fsanitize=thread;-fno-omit-frame-pointer>")
  target_link_options(lob_options INTERFACE "$<$<CONFIG:Debug>:-fsanitize=thread>")
elseif(LOB_SANITIZE)
  target_compile_options(lob_options INTERFACE
    "$<$<CONFIG:Debug>:-fsanitize=address,undefined;-fno-sanitize-recover=undefined;-fno-omit-frame-pointer>")
  target_link_options(lob_options INTERFACE "$<$<CONFIG:Debug>:-fsanitize=address,undefined>")
endif()

# Release: -O3 plus host CPU tuning (x86 and GCC take -march, Apple clang on arm64 may want -mcpu).
target_compile_options(lob_options INTERFACE "$<$<CONFIG:Release>:-O3>")
if(LOB_NATIVE)
  include(CheckCXXCompilerFlag)
  check_cxx_compiler_flag("-march=native" LOB_HAS_MARCH_NATIVE)
  check_cxx_compiler_flag("-mcpu=native" LOB_HAS_MCPU_NATIVE)
  if(LOB_HAS_MARCH_NATIVE)
    target_compile_options(lob_options INTERFACE "$<$<CONFIG:Release>:-march=native>")
  elseif(LOB_HAS_MCPU_NATIVE)
    target_compile_options(lob_options INTERFACE "$<$<CONFIG:Release>:-mcpu=native>")
  endif()
endif()

# ---------------------------------------------------------------------------
add_subdirectory(src)
add_subdirectory(apps)

if(LOB_BUILD_TESTS)
  include(FetchContent)
  FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG        v2.4.12
    GIT_SHALLOW    TRUE
    SYSTEM)  # third-party headers must not trip our -Werror
  FetchContent_MakeAvailable(doctest)

  enable_testing()
  add_subdirectory(tests)
endif()
