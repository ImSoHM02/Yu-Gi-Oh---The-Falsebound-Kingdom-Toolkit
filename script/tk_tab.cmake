# Included by ../CMakeLists.txt with the target fk_toolkit defined: the Scripts tab (scripts_tab.cpp) links the script engine and
# its code editor (code_edit.cpp).
target_link_libraries(fk_toolkit PRIVATE fks_core)
target_sources(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/code_edit.cpp")
# The Map view (placement_view.cpp) draws on the shared map view (../map/map_view.h).
target_sources(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/placement_view.cpp" "${CMAKE_CURRENT_LIST_DIR}/new_mission.cpp")
target_include_directories(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../map")
# The route editor (route_view.cpp: the Map view's Enemy routes mode) and its model, file and checks (routes.cpp).
target_sources(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/route_view.cpp" "${CMAKE_CURRENT_LIST_DIR}/routes.cpp")
