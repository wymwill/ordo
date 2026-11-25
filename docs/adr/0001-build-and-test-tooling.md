# ADR 0001: CMake presets, doctest via FetchContent, one static library per module

**Status:** accepted (M0)

## Context
Must build on Apple clang (macOS, arm64) and GCC (Linux) with identical commands, and keep
module boundaries honest.

## Decision
* CMake ≥ 3.25 with `CMakePresets.json` (`debug`, `release`, `ci-*`).
* All flags live on one INTERFACE target `lob::options`.
  Debug: ASan + UBSan with `-fno-sanitize-recover=undefined`. Release: `-O3` + `-march=native`
  (or `-mcpu=native` where that's what the compiler accepts, e.g. Apple clang on arm64).
* doctest v2.4.12 via FetchContent, marked `SYSTEM` so its headers never trip `-Werror`.
* Each `src/<module>` is a static library `lob::<module>` that links only the modules below it.

## Consequences
* First configure needs network access (or a pre-populated `FETCHCONTENT_BASE_DIR`).
* `-march=native` binaries are not portable; fine for benchmarks, never ship them.
* The sanitizer runtime adds ~2× slowdown in Debug: never benchmark Debug builds.
