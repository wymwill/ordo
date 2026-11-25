# Test-only helpers: doctest main, printing, scenario builders, the event ledger.
add_library(lob_test_main STATIC unit/doctest_main.cpp)
target_link_libraries(lob_test_main PUBLIC doctest::doctest lob_options)

add_library(lob_test_support STATIC support/printing.cpp support/ledger.cpp)
target_include_directories(lob_test_support PUBLIC support)
target_link_libraries(lob_test_support PUBLIC lob_matching)

# One unit-test executable per module: test_<module> from unit/<module>_test.cpp.
foreach(module core book matching risk journal protocol feed net)
  add_executable(test_${module} unit/${module}_test.cpp)
  target_link_libraries(test_${module} PRIVATE lob_test_main lob_${module})
  add_test(NAME test_${module} COMMAND test_${module})
endforeach()
target_link_libraries(test_book PRIVATE lob_test_support)
target_link_libraries(test_matching PRIVATE lob_test_support)

# Differential test: engine vs reference model on random commands (see docs/verification.md).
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

# golden/ (M2) and fuzz/ (M6) get targets when they get code.
