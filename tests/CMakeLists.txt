# Shared doctest main, compiled once.
add_library(lob_test_main STATIC unit/doctest_main.cpp)
target_link_libraries(lob_test_main PUBLIC doctest::doctest lob_options)

# One test executable per module: test_<module> from unit/<module>_test.cpp.
foreach(module core book matching risk journal protocol feed net)
  add_executable(test_${module} unit/${module}_test.cpp)
  target_link_libraries(test_${module} PRIVATE lob_test_main lob_${module})
  add_test(NAME test_${module} COMMAND test_${module})
endforeach()

# randomized/ (M1), golden/ (M4) and fuzz/ (M4) get targets when they get code.
