# lob_add_module(<name> SOURCES <files...> DEPS <modules...>)
#
# Creates static library lob_<name> (alias lob::<name>). Headers are included as
# "<name>/file.hpp" relative to src/. DEPS must point *down* the dependency graph
# documented in docs/architecture.md; linking upward is a design bug.
function(lob_add_module name)
  cmake_parse_arguments(ARG "" "" "SOURCES;DEPS" ${ARGN})
  add_library(lob_${name} STATIC ${ARG_SOURCES})
  add_library(lob::${name} ALIAS lob_${name})
  target_include_directories(lob_${name} PUBLIC ${PROJECT_SOURCE_DIR}/src)
  target_link_libraries(lob_${name} PUBLIC lob::options)
  foreach(dep IN LISTS ARG_DEPS)
    target_link_libraries(lob_${name} PUBLIC lob::${dep})
  endforeach()
endfunction()
