# Read by CMake inside POORIA Game's own, unmodified build
# (CMAKE_PROJECT_pooria_game_INCLUDE, set by integrations/build.py). Game's
# natives look for unknown names with por_core_native_find(); the audio natives
# are put in between.
function(pau_join)
  set_source_files_properties(runtime/pg_core.c PROPERTIES COMPILE_DEFINITIONS "por_core_native_find=pau_chain_find")
  add_library(pau_chain STATIC "${PAU_ROOT}/runtime/pau_link.c")
  target_compile_definitions(pau_chain PRIVATE native_find=pau_chain_find)
  target_include_directories(pau_chain PRIVATE "${PAU_ROOT}/runtime")
  target_link_libraries(pau_chain PUBLIC "${PAU_LIB}" pooria)
  if(APPLE)
    target_link_libraries(pau_chain PUBLIC "-framework CoreMIDI" "-framework CoreServices")
  elseif(WIN32)
    target_link_libraries(pau_chain PUBLIC winmm ole32)
  else()
    target_link_libraries(pau_chain PUBLIC dl pthread)
  endif()
  target_link_libraries(pg_runtime PUBLIC pau_chain)
endfunction()
cmake_language(DEFER CALL pau_join)
