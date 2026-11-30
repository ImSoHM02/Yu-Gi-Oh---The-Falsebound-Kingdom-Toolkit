# The Falsebound Kingdom Toolkit (fk_toolkit: model viewer and extractor, model importer, disc patcher, and the tabs that join later) and
# fk_isotool (the Patch tab's command-line twin) for Yu-Gi-Oh! The Falsebound Kingdom (README.md, IMPORT.md). Separate programs in their
# own repository; for now they build inside the PC port's CMake project (port/CMakeLists.txt adds this directory when it exists).
# fk_toolkit reads the disc itself (nod), converts model archives with the port's converter (port_dat), draws them with the game's own HSD
# library (decomp_game, only the HSD objects the linker needs) through Aurora, exports glTF and PNG, imports glTF onto a donor's skeleton
# (the archive writer) and patches disc images with fk_iso (plain C, shared with fk_isotool).
get_filename_component(MV_PORT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

# fk_iso: the disc patcher library (isotool/fk_iso.h), plain C, no Aurora.
add_library(fk_iso STATIC isotool/fk_iso.c)
target_include_directories(fk_iso PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(fk_iso PROPERTIES POSITION_INDEPENDENT_CODE ON)

# fk_isotool: the command-line twin of the Patch tab.
add_executable(fk_isotool isotool/fk_isotool.c)
target_link_libraries(fk_isotool PRIVATE fk_iso)
set_target_properties(fk_isotool PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# ---- fk_script: mission script disassembler / assembler / validator (script/, SCRIPTS.md). Plain C, no Aurora. ----
# fks_core is the engine (the Scripts tab, script/scripts_tab.cpp, links it); fk_script is the command line tool on top of it.
add_library(fks_core STATIC
  script/fks_util.c script/fks_ops.c script/fks_disc.c script/fks_dis.c script/fks_asm.c script/fks_check.c script/fks_bytes.c)
target_include_directories(fks_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/script")
set_target_properties(fks_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(fk_script script/fk_script.c)
target_link_libraries(fk_script PRIVATE fks_core fkd_core)
set_target_properties(fk_script PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
# ---- end fk_script ----

# ---- fke_patch: the "More cut-scene numbers" code patch (event/fke_patch.h). Plain C, no dependencies: the data engine reads it to
# keep its text out of the cut-scene area, the cut-scene engine writes it. ----
add_library(fke_patch STATIC event/fke_patch.c)
target_include_directories(fke_patch PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/event")
set_target_properties(fke_patch PROPERTIES POSITION_INDEPENDENT_CODE ON)
# ---- end fke_patch ----

# ---- fk_data: the game's tables and text bank in main.dol (data/, DATA.md). Plain C, no Aurora. ----
# fkd_core is the engine (the Text & Data tab, data/data_tab.cpp, links it); fk_data is the command-line tool on top of it.
add_library(fkd_core STATIC data/fkd_core.c data/fkd_tables.c data/fkd_toml.c data/fka.c)
target_include_directories(fkd_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/data")
target_link_libraries(fkd_core PUBLIC fk_iso fke_patch)
set_target_properties(fkd_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(fk_data data/fk_data.c)
target_link_libraries(fk_data PRIVATE fkd_core fk_iso)
set_target_properties(fk_data PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
# ---- end fk_data ----

# ---- fk_event: the cut-scene (event script) block in main.dol (event/, EVENTS.md). Plain C, no Aurora. ----
# fke_core is the engine (the Cut-scenes tab, event/events_tab.cpp, links it); fk_event is the command-line tool on top of it. It uses
# fks_core for the disc reader, the text bank and the diagnostics, and fkd_core to repack the text bank around the cut-scene area of the
# "More cut-scene numbers" code patch.
add_library(fke_core STATIC event/fke_ops.c event/fke_core.c)
target_include_directories(fke_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/event")
target_link_libraries(fke_core PUBLIC fks_core fkd_core fke_patch)
set_target_properties(fke_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(fk_event event/fk_event.c)
target_link_libraries(fk_event PRIVATE fke_core)
set_target_properties(fk_event PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")

# The mod-folder output (isotool/fk_mod.h): main.dol read back as table, text and cut-scene edits.
add_library(fk_mod STATIC isotool/fk_mod.c)
target_include_directories(fk_mod PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/isotool")
target_link_libraries(fk_mod PUBLIC fk_iso fkd_core fke_core)
set_target_properties(fk_mod PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(fk_isotool PRIVATE fk_mod)
# ---- end fk_event ----

# ---- fk_stage: new map stages (stage/, STAGES.md). Plain C, no Aurora, no disc. ----
# fkst_core is the engine (the Stages tab, stage/stage_tab.cpp, links it): terrain, painting, checks, generated scenery and minimap, the
# stage entry and the mod folder's files; fk_stage is the command-line tool on top of it.
add_library(fkst_core STATIC stage/fkst_core.c stage/fkst_gen.c stage/fkst_hsd.c stage/fkst_vg.c stage/fkst_vgw.c stage/fkst_vshape.c stage/fkst_curve.c stage/fkst_coast.c)
target_include_directories(fkst_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/stage")
set_target_properties(fkst_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_executable(fk_stage stage/fk_stage.c)
target_link_libraries(fk_stage PRIVATE fkst_core fkd_core)
set_target_properties(fk_stage PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
# ---- end fk_stage ----

if (AURORA_LIBS)
  add_library(mv_core STATIC
    mv_disc.c mv_catalog.c mv_scene.c mv_model.c mv_export.c
    mv_texdec.c mv_tpl.c mv_glue.c
    mv_hsdarc.c mv_arctest.c mv_arcwalk.c mv_json.c mv_texenc.c mv_gltf.c mv_gltfprop.c mv_import.c mv_census.c mv_pose.c mv_stage.c
    "${MV_PORT_DIR}/src/gx_chan.c" "${MV_PORT_DIR}/src/sdk_gx.c" "${MV_PORT_DIR}/src/sdk_os.c")
  # zlib: the PNG reader of the importer (mv_texenc.c)
  target_link_libraries(mv_core PUBLIC decomp_env port_dat ${AURORA_LIBS} ZLIB::ZLIB)
  target_include_directories(mv_core PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
  # stb_image (third_party/stb): the glTF prop converter's PNG and JPEG textures (mv_gltfprop.c, its own static copy)
  target_include_directories(mv_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")

  # The tabs: tk_tab_*.cpp here, and any <folder>/*_tab.cpp directly under this directory (tk_tab.h "Adding a tab"). A folder may bring
  # more sources or libraries with a tk_tab.cmake file, included below with the target fk_toolkit defined.
  file(GLOB TK_TABS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tk_tab_*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/*/*_tab.cpp")
  file(GLOB TK_TAB_CMAKE CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/*/tk_tab.cmake")
  add_executable(fk_toolkit WIN32 tk_main.cpp tk_app.cpp tk_areas.cpp tk_ui.cpp tk_docks.cpp tk_modelpane.cpp tk_testgame.cpp ${TK_TABS}
    "${MV_PORT_DIR}/src/win_console.c" "${MV_PORT_DIR}/src/port_screenshot.c" "${MV_PORT_DIR}/src/port_test_window.c")
  set_target_properties(fk_toolkit PROPERTIES CXX_STANDARD 20 CXX_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
  target_include_directories(fk_toolkit PRIVATE "${MV_PORT_DIR}/src" "${CMAKE_CURRENT_SOURCE_DIR}" ${AURORA_INCLUDE})
  target_link_libraries(fk_toolkit PRIVATE mv_core fk_iso fk_mod decomp_game ${AURORA_LIBS})
  if (MSVC)
    target_link_options(fk_toolkit PRIVATE /errorlimit:0)
  endif ()
  foreach (tk_cmake IN LISTS TK_TAB_CMAKE)
    include("${tk_cmake}")
  endforeach ()
  # Next to the program: the bundled code face (fonts/, with its OFL licence) and the guides the start screen opens (guides/).
  add_custom_command(TARGET fk_toolkit POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:fk_toolkit>/fonts" "$<TARGET_FILE_DIR:fk_toolkit>/guides"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/CascadiaMono-Regular.ttf" "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/CascadiaMono-Bold.ttf"
      "${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/OFL-CascadiaMono.txt" "$<TARGET_FILE_DIR:fk_toolkit>/fonts"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_CURRENT_SOURCE_DIR}/MANUAL.md" "${CMAKE_CURRENT_SOURCE_DIR}/SCRIPTS.md" "${CMAKE_CURRENT_SOURCE_DIR}/EVENTS.md"
      "${CMAKE_CURRENT_SOURCE_DIR}/DATA.md" "${CMAKE_CURRENT_SOURCE_DIR}/IMPORT.md" "${CMAKE_CURRENT_SOURCE_DIR}/STAGES.md"
      "$<TARGET_FILE_DIR:fk_toolkit>/guides"
    VERBATIM)
  aurora_copy_runtime_dlls(fk_toolkit)
  # The stand-in program of the "Test in game" test (tools/testgame_test.py): records the arguments it is started with.
  add_executable(tk_argrec tools/tk_argrec.c)
  set_target_properties(tk_argrec PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
  add_dependencies(fk_toolkit tk_argrec)
endif ()
