# Included by ../CMakeLists.txt with the target fk_toolkit defined: the Scene tab (scene_tab.cpp). The read-back of captures
# (sc_readback.cpp) uses Aurora's encoder-task extension point and one Aurora-internal header (lib/webgpu/gpu.hpp, for the texture the
# picture is resolved into), so it needs Aurora's lib/ folder on the include path. Background images are read with stb_image
# (third_party/stb, public domain or MIT, see its LICENSE).
target_sources(fk_toolkit PRIVATE "${CMAKE_CURRENT_LIST_DIR}/sc_readback.cpp" "${CMAKE_CURRENT_LIST_DIR}/sc_doc.cpp" "${CMAKE_CURRENT_LIST_DIR}/sc_image.c"
  "${CMAKE_CURRENT_LIST_DIR}/sc_ik.cpp" "${CMAKE_CURRENT_LIST_DIR}/sc_animenc.cpp")
target_include_directories(fk_toolkit PRIVATE "${PORT_AURORA_DIR}/lib" "${CMAKE_CURRENT_LIST_DIR}" "${CMAKE_CURRENT_LIST_DIR}/../third_party/stb")
