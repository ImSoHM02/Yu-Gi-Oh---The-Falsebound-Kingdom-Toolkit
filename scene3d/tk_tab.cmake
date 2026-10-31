# Included by ../CMakeLists.txt with the target fk_toolkit defined: the shared 3D scene editor (s3d_editor.h) the place tabs use. Its C
# side (s3d_gfx.c) walks HSD joint trees, so it is built like mv_core (with the decomp's environment). The thumbnails are read back with
# the Scene tab's read-back (scene/sc_readback.cpp, compiled by scene/tk_tab.cmake).
add_library(s3d_gfx STATIC "${CMAKE_CURRENT_LIST_DIR}/s3d_gfx.c")
target_link_libraries(s3d_gfx PUBLIC mv_core)
target_sources(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/s3d_editor.cpp" "${CMAKE_CURRENT_LIST_DIR}/s3d_browser.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/s3d_test.cpp" "${CMAKE_CURRENT_LIST_DIR}/s3d_arcinfo.cpp" "${CMAKE_CURRENT_LIST_DIR}/s3d_props.cpp"
  "${CMAKE_CURRENT_LIST_DIR}/s3d_props_ui.cpp")
target_include_directories(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}" "${CMAKE_CURRENT_LIST_DIR}/../scene")
target_link_libraries(fk_toolkit PRIVATE s3d_gfx)
