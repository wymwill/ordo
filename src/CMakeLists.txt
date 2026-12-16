# One static library per module. Each links ONLY the modules below it:
# core <- book <- matching <- risk/journal/protocol <- net <- exchange; feed depends on book.
# Headers are included as "module/file.hpp".

add_library(lob_core STATIC core/clock.cpp)
target_include_directories(lob_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(lob_core PUBLIC lob_options)

add_library(lob_book STATIC book/order_book.cpp)
target_link_libraries(lob_book PUBLIC lob_core)

add_library(lob_matching STATIC matching/matching_engine.cpp)
target_link_libraries(lob_matching PUBLIC lob_book)

add_library(lob_risk STATIC risk/risk_checker.cpp)
target_link_libraries(lob_risk PUBLIC lob_matching)

add_library(lob_journal STATIC journal/journal.cpp)
target_link_libraries(lob_journal PUBLIC lob_matching)

add_library(lob_protocol STATIC protocol/codec.cpp protocol/market_data.cpp)
target_link_libraries(lob_protocol PUBLIC lob_matching)

add_library(lob_feed STATIC feed/apply.cpp feed/lobster.cpp feed/lobster_book.cpp feed/itch.cpp)
target_link_libraries(lob_feed PUBLIC lob_book)

add_library(lob_net STATIC net/poller.cpp net/tcp_gateway.cpp net/udp_publisher.cpp)
target_link_libraries(lob_net PUBLIC lob_protocol)

find_package(Threads REQUIRED)
add_library(lob_exchange STATIC exchange/affinity.cpp exchange/exchange.cpp)
target_link_libraries(lob_exchange PUBLIC lob_net Threads::Threads)
