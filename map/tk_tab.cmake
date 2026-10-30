# Included by ../CMakeLists.txt with the target fk_toolkit defined: the map view (map_view.h), a component the tabs share, and its
# plain C side (fkm.h: a stage's terrain and bases), which the command-line tools may link too.
add_library(fkm_core STATIC "${CMAKE_CURRENT_LIST_DIR}/fkm_stage.c")
target_include_directories(fkm_core PUBLIC "${CMAKE_CURRENT_LIST_DIR}")
target_link_libraries(fk_toolkit PRIVATE fkm_core)
target_sources(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/map_view.cpp")
