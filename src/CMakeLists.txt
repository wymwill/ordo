# Order matters only for readability: each module lists the modules it may depend on.
# See docs/architecture.md for the graph.
lob_add_module(core     SOURCES core/module.cpp)
lob_add_module(book     SOURCES book/module.cpp     DEPS core)
lob_add_module(matching SOURCES matching/module.cpp DEPS book)
lob_add_module(risk     SOURCES risk/module.cpp     DEPS matching)
lob_add_module(journal  SOURCES journal/module.cpp  DEPS matching)
lob_add_module(protocol SOURCES protocol/module.cpp DEPS matching)
lob_add_module(feed     SOURCES feed/module.cpp     DEPS book)
lob_add_module(net      SOURCES net/module.cpp      DEPS protocol)
