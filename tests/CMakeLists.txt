# Test-only helpers: doctest main, printing, scenario builders, the event ledger.
add_library(lob_test_main STATIC unit/doctest_main.cpp)
target_link_libraries(lob_test_main PUBLIC doctest::doctest lob_options)

add_library(lob_test_support STATIC support/printing.cpp support/ledger.cpp)
target_include_directories(lob_test_support PUBLIC support)
target_link_libraries(lob_test_support PUBLIC lob_matching)

# One unit-test executable per module: test_<module> from unit/<module>_test.cpp.
foreach(module core book matching risk journal protocol feed net exchange)
  add_executable(test_${module} unit/${module}_test.cpp)
  target_link_libraries(test_${module} PRIVATE lob_test_main lob_${module})
  add_test(NAME test_${module} COMMAND test_${module})
endforeach()
target_link_libraries(test_book PRIVATE lob_test_support)
target_link_libraries(test_matching PRIVATE lob_test_support)

# Lock-free SPSC ring: unit tests and two-thread stress tests. Also the target of the tsan preset.
find_package(Threads REQUIRED)
add_executable(test_spsc_ring unit/spsc_ring_test.cpp)
target_link_libraries(test_spsc_ring PRIVATE lob_test_main lob_core Threads::Threads)
add_test(NAME test_spsc_ring COMMAND test_spsc_ring)

# Heap allocations on the hot path: replaces global operator new, so it gets its own binary.
add_executable(test_allocations alloc/allocation_test.cpp randomized/order_flow.cpp)
target_include_directories(test_allocations PRIVATE randomized)
target_link_libraries(test_allocations PRIVATE lob_test_main lob_test_support)
add_test(NAME test_allocations COMMAND test_allocations)

# Differential test: engine vs reference model on random commands.
# CTest runs a short version; run the binary by hand for millions of ops.
add_executable(test_differential
  randomized/differential_main.cpp
  randomized/reference_engine.cpp
  randomized/order_flow.cpp)
target_include_directories(test_differential PRIVATE randomized)
target_link_libraries(test_differential PRIVATE lob_test_support)
add_test(NAME test_differential
  COMMAND test_differential --seed 1 --seeds 2 --ops 5000
          --regressions ${CMAKE_CURRENT_SOURCE_DIR}/randomized/regression_seeds.txt)

# Golden replay: every LOBSTER day in data/lobster/ through apps/replay.
# Skipped (exit 77) when the data is not there, e.g. in CI.
add_test(NAME golden_lobster
  COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/golden/run_golden.sh $<TARGET_FILE:replay>
          ${PROJECT_SOURCE_DIR}/data/lobster)
set_tests_properties(golden_lobster PROPERTIES SKIP_RETURN_CODE 77)

# fuzz/ gets targets when it gets code.
