# Included by ../CMakeLists.txt with the target fk_toolkit defined: the Scripts tab (scripts_tab.cpp) links the script engine and
# its code editor (code_edit.cpp).
target_link_libraries(fk_toolkit PRIVATE fks_core)
target_sources(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/code_edit.cpp")
