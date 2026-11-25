add_executable(exchange exchange/main.cpp)
target_link_libraries(exchange PRIVATE lob_net lob_risk lob_journal)

add_executable(replay replay/main.cpp)
target_link_libraries(replay PRIVATE lob_feed)

add_executable(bench bench/main.cpp)
target_link_libraries(bench PRIVATE lob_matching)

add_executable(book_viewer book_viewer/main.cpp)
target_link_libraries(book_viewer PRIVATE lob_book)
