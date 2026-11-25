# ADR 0001: Plain CMake with presets, doctest via FetchContent, one static library per module

**Status:** accepted (M0)

## Context
Must build on Apple clang (macOS, arm64) and GCC (Linux) with identical commands, keep
module boundaries honest, and stay easy to read.

## Decision
* CMake ≥ 3.25 with `CMakePresets.json` (`debug`, `release`, and `ci-*` = same with `-Werror`).
* No helper functions or `cmake/` folder. The root `CMakeLists.txt` holds all flags on one
  INTERFACE target `lob_options`, and `src/CMakeLists.txt` uses plain
  `add_library` / `target_link_libraries`.
* Debug: ASan + UBSan with `-fno-sanitize-recover=undefined`. Release: `-O3` + `-march=native`
  (or `-mcpu=native` where that is what the compiler accepts, e.g. Apple clang on arm64).
* doctest v2.4.12 via FetchContent, marked `SYSTEM` so its headers never trip `-Werror`.
* Each `src/<module>` is a static library `lob_<module>` linking only the modules below it.

## Consequences
* First configure needs network access (or a pre-populated `FETCHCONTENT_BASE_DIR`).
* `-march=native` binaries are not portable; fine for benchmarks, never ship them.
* Sanitizers slow Debug a lot: never benchmark Debug builds.
