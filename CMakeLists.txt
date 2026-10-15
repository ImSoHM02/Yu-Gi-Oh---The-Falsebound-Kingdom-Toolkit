# fk_modelview (model viewer, extractor and importer) and fk_isotool (disc patcher) for Yu-Gi-Oh! The Falsebound Kingdom
# (README.md, IMPORT.md). Separate programs in their own repository; for now they build inside the PC port's CMake project
# (port/CMakeLists.txt adds this directory when it exists). fk_modelview reads the disc itself (nod), converts model archives with
# the port's converter (port_dat), draws them with the game's own HSD library (decomp_game, only the HSD objects the linker needs)
# through Aurora, exports glTF and PNG, and imports glTF onto a donor's skeleton (the archive writer). fk_isotool is plain C.
get_filename_component(MV_PORT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

if (AURORA_LIBS)
  add_library(mv_core STATIC
    mv_disc.c mv_catalog.c mv_scene.c mv_model.c mv_export.c
    mv_texdec.c mv_tpl.c mv_glue.c
    mv_hsdarc.c mv_arctest.c mv_arcwalk.c mv_json.c mv_texenc.c mv_import.c
    "${MV_PORT_DIR}/src/gx_chan.c" "${MV_PORT_DIR}/src/sdk_gx.c" "${MV_PORT_DIR}/src/sdk_os.c")
  # zlib: the PNG reader of the importer (mv_texenc.c)
  target_link_libraries(mv_core PUBLIC decomp_env port_dat ${AURORA_LIBS} ZLIB::ZLIB)
  target_include_directories(mv_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
  add_executable(fk_modelview WIN32 mv_main.cpp "${MV_PORT_DIR}/src/win_console.c" "${MV_PORT_DIR}/src/port_screenshot.c")
  set_target_properties(fk_modelview PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
  target_include_directories(fk_modelview PRIVATE "${MV_PORT_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}" ${AURORA_INCLUDE})
  target_link_libraries(fk_modelview PRIVATE mv_core decomp_game ${AURORA_LIBS})
  if (MSVC)
    target_link_options(fk_modelview PRIVATE /errorlimit:0)
  endif ()
  aurora_copy_runtime_dlls(fk_modelview)
endif ()

# fk_isotool: the disc patcher (IMPORT.md), plain C, no Aurora.
add_executable(fk_isotool isotool/fk_isotool.c)
set_target_properties(fk_isotool PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# ---- fk_script: mission script disassembler / assembler / validator (script/, SCRIPTS.md). Plain C, no Aurora. ----
# fks_core is the engine (the toolkit's Scripts tab links it); fk_script is the command line tool on top of it.
add_library(fks_core STATIC
  script/fks_util.c script/fks_ops.c script/fks_disc.c script/fks_dis.c script/fks_asm.c script/fks_check.c)
target_include_directories(fks_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/script")
add_executable(fk_script script/fk_script.c)
target_link_libraries(fk_script PRIVATE fks_core)
set_target_properties(fk_script PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
# ---- end fk_script ----
