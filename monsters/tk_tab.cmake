# Included by ../CMakeLists.txt with the target fk_toolkit defined: the New monsters tab (monsters_tab.cpp) and its engine (newmon.cpp)
# use the data engine's monster table and text bank.
target_sources(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/newmon.cpp" "${CMAKE_CURRENT_LIST_DIR}/fxskin.cpp")
target_link_libraries(fk_toolkit PRIVATE fkd_core)
target_include_directories(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../data")
