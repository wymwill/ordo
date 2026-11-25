# Shared doctest main, compiled once.
add_library(lob_test_main STATIC unit/doctest_main.cpp)
target_link_libraries(lob_test_main PUBLIC doctest::doctest lob::options)

# lob_add_test(<name> <source> <libs...>) -> executable registered with CTest
function(lob_add_test name source)
  add_executable(${name} ${source})
  target_link_libraries(${name} PRIVATE lob_test_main ${ARGN})
  add_test(NAME ${name} COMMAND ${name})
endfunction()

foreach(m core book matching risk journal protocol feed net)
  lob_add_test(test_${m} unit/${m}_test.cpp lob::${m})
endforeach()

# randomized/ (M1), golden/ (M4) and fuzz/ (M4) get targets when they get code.
