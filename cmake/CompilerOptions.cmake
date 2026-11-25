# One INTERFACE target that every lob target links. Keeps flags in one place.
include(CheckCXXCompilerFlag)

add_library(lob_options INTERFACE)
add_library(lob::options ALIAS lob_options)

target_compile_options(lob_options INTERFACE -Wall -Wextra -Wpedantic)
if(LOB_WERROR)
  target_compile_options(lob_options INTERFACE -Werror)
endif()

# Debug: sanitizers. UB is fatal (no-recover) so tests fail loudly instead of printing and passing.
if(LOB_SANITIZE)
  set(_lob_san -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
  target_compile_options(lob_options INTERFACE "$<$<CONFIG:Debug>:${_lob_san}>")
  target_link_options(lob_options INTERFACE
    "$<$<CONFIG:Debug>:-fsanitize=address,undefined>")
endif()

# Release: -O3 plus native CPU tuning. Apple clang on arm64 wants -mcpu=native, x86 wants -march=native.
target_compile_options(lob_options INTERFACE "$<$<CONFIG:Release>:-O3>")
if(LOB_NATIVE)
  check_cxx_compiler_flag("-march=native" LOB_HAS_MARCH_NATIVE)
  check_cxx_compiler_flag("-mcpu=native" LOB_HAS_MCPU_NATIVE)
  if(LOB_HAS_MARCH_NATIVE)
    target_compile_options(lob_options INTERFACE "$<$<CONFIG:Release>:-march=native>")
  elseif(LOB_HAS_MCPU_NATIVE)
    target_compile_options(lob_options INTERFACE "$<$<CONFIG:Release>:-mcpu=native>")
  else()
    message(WARNING "No native CPU flag supported by ${CMAKE_CXX_COMPILER_ID}")
  endif()
endif()
