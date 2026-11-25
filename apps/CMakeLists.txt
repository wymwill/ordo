function(lob_add_app name)
  cmake_parse_arguments(ARG "" "" "DEPS" ${ARGN})
  add_executable(${name} ${name}/main.cpp)
  target_link_libraries(${name} PRIVATE ${ARG_DEPS})
endfunction()

lob_add_app(exchange    DEPS lob::net lob::risk lob::journal)  # M7: the full exchange process
lob_add_app(replay      DEPS lob::feed lob::matching)          # M4: replay LOBSTER / ITCH files
lob_add_app(bench       DEPS lob::matching)                    # M2: latency / throughput harness
lob_add_app(book_viewer DEPS lob::book)                        # print a book's depth for debugging
