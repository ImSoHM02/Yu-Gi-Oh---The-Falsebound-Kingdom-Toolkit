# Included by ../CMakeLists.txt with the target fk_toolkit defined: the Cut-scenes tab (events_tab.cpp) links the cut-scene engine; it
# uses the Scripts tab's code editor (script/code_edit.cpp, added by script/tk_tab.cmake).
target_link_libraries(fk_toolkit PRIVATE fke_core)
