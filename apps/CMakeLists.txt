add_executable(exchange exchange/main.cpp)
target_link_libraries(exchange PRIVATE lob_exchange)

# Tick-to-trade: client order over TCP -> trade datagram back over UDP, through all three threads.
add_executable(bench_tick_to_trade bench/tick_to_trade_main.cpp)
target_link_libraries(bench_tick_to_trade PRIVATE lob_exchange)

add_executable(replay replay/main.cpp)
target_link_libraries(replay PRIVATE lob_feed)

# The benchmark reuses the test order-flow generator and ledger, so it needs the test tree.
if(LOB_BUILD_TESTS)
  add_executable(bench bench/main.cpp ${PROJECT_SOURCE_DIR}/tests/randomized/order_flow.cpp)
  target_include_directories(bench PRIVATE ${PROJECT_SOURCE_DIR}/tests/randomized)
  target_link_libraries(bench PRIVATE lob_test_support lob_risk)

  # ITCH parser throughput on a synthetic stream.
  add_executable(bench_itch bench/itch_main.cpp)
  target_include_directories(bench_itch PRIVATE ${PROJECT_SOURCE_DIR}/tests/randomized)
  target_link_libraries(bench_itch PRIVATE lob_feed lob_test_support)
endif()

# SPSC ring throughput and round-trip latency between two threads.
find_package(Threads REQUIRED)
add_executable(bench_spsc bench/spsc_main.cpp)
target_link_libraries(bench_spsc PRIVATE lob_core Threads::Threads)

add_executable(book_viewer book_viewer/main.cpp)
target_link_libraries(book_viewer PRIVATE lob_matching lob_feed)
