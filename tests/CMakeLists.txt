add_executable(akriti_tests
  test_main.cpp
  test_document.cpp
  test_sculpt.cpp test_sculpt_model.cpp
  test_update.cpp
  test_geometry.cpp
  test_naming.cpp
  test_commands.cpp test_units.cpp test_open_items.cpp
  test_cursor.cpp test_tracking.cpp test_pushpull.cpp test_skp.cpp
  test_onefile.cpp
  test_fingers.cpp
  test_ribbon.cpp
  test_toolbars.cpp
  ../app/src/ribbon.cpp
  ../app/src/toolbars.cpp
  test_rhino_keys.cpp
  ../app/src/rhino_keys.cpp
  test_prefs.cpp
  ../app/src/prefs.cpp
  test_io.cpp test_ish.cpp test_large_files.cpp test_beside.cpp test_light_shapes.cpp ../app/src/beside.cpp
  test_graph.cpp
  test_drafting.cpp
  test_bim.cpp
  test_surfaces.cpp
  test_modelling.cpp
  test_selection_commands.cpp
  test_everyday.cpp
  test_cleanup.cpp
  test_visibility.cpp
  test_holes.cpp
  test_clipping.cpp test_scenes.cpp test_edges.cpp
  test_history.cpp
  test_nurbs.cpp
  test_materials.cpp test_looks.cpp
  test_mapping.cpp
  test_nurbs_edit.cpp
  test_layers.cpp test_layouts.cpp test_pages.cpp
  test_transforms.cpp
  test_flows.cpp
  test_mesh.cpp test_reverse.cpp test_blocks.cpp test_curves.cpp test_solid_edit.cpp test_shaping.cpp test_wrap.cpp test_light.cpp test_subd.cpp test_more.cpp
  test_annotations.cpp test_notes_follow.cpp test_make2d.cpp test_3dm_notes.cpp
  test_draft_geom.cpp test_lose_work.cpp test_curve_faults.cpp test_solid_faults.cpp test_mesh_faults.cpp test_surface_faults.cpp test_selection_faults.cpp test_left_faults.cpp test_high_curves.cpp test_high_surfaces.cpp test_high_solids.cpp test_high_editing.cpp test_high_settings.cpp test_high_mesh.cpp
  test_draft_commands.cpp
  test_draft_more.cpp test_draft_extra.cpp test_draft_lisp.cpp
  test_draft_display.cpp test_draft_dims.cpp
  test_draft_file.cpp
  test_draft_text.cpp test_print.cpp
  test_nesting.cpp
  test_nest_job.cpp
  test_ai.cpp
  test_ai_steel.cpp
  test_ai_chat.cpp
  test_ai_headless.cpp
  test_ai_bim.cpp test_revit_libraries.cpp
  test_ai_coverage.cpp
  test_pdf_join.cpp
  test_ai_connect.cpp
  test_properties.cpp
  test_faults_surfaces.cpp test_faults_solids.cpp test_faults_data.cpp
  test_picking.cpp
  test_preview_options.cpp
  test_work.cpp test_trace.cpp
  test_parts.cpp
  test_steel_model.cpp test_steel_joints.cpp test_steel_numbering.cpp test_steel_output.cpp test_steel_drawings.cpp test_steel_keys.cpp test_steel_select.cpp test_steel_handles.cpp test_steel_pictures.cpp test_steel_settings.cpp test_steel_units.cpp test_steel_faults.cpp)
target_include_directories(akriti_tests PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_link_libraries(akriti_tests PRIVATE akriti::core akriti::ai akriti_skp)
target_compile_definitions(akriti_tests PRIVATE AKRITI_SKP_SAMPLES="${openskp_SOURCE_DIR}/packages/cpp/tests/fixtures")
target_compile_definitions(akriti_tests PRIVATE AKRITI_TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data")
if(TARGET OpenNURBS)
  # Texture mappings are compared with openNURBS's own.
  target_link_libraries(akriti_tests PRIVATE OpenNURBS)
  target_compile_definitions(akriti_tests PRIVATE AKRITI_TEST_OPENNURBS)
endif()
add_test(NAME core COMMAND akriti_tests)
add_executable(akriti_link_tests test_link.cpp test_main.cpp
  test_bim_make.cpp test_bim_drawings.cpp test_bim_families.cpp test_bim_openings.cpp test_bim_library.cpp)
target_include_directories(akriti_link_tests PRIVATE ${doctest_SOURCE_DIR}/doctest)
target_link_libraries(akriti_link_tests PRIVATE akriti::link nlohmann_json::nlohmann_json)
add_test(NAME link COMMAND akriti_link_tests)
if(TARGET akriti_render)
  add_executable(akriti_render_tests test_render.cpp test_rendered_view.cpp ../app/src/scene_path.cpp test_main.cpp)
  target_include_directories(akriti_render_tests PRIVATE ${doctest_SOURCE_DIR}/doctest)
  target_link_libraries(akriti_render_tests PRIVATE akriti::core akriti::render)
  # Needs a GPU or a software Vulkan driver (lavapipe); CI runs it on Linux only.
  add_test(NAME render COMMAND akriti_render_tests)
  set_tests_properties(render PROPERTIES LABELS gpu)
endif()
if(TARGET akriti_python_embed)
  add_executable(akriti_python_tests test_python.cpp test_main.cpp)
  target_include_directories(akriti_python_tests PRIVATE ${doctest_SOURCE_DIR}/doctest)
  target_link_libraries(akriti_python_tests PRIVATE akriti_python_embed)
  add_test(NAME python COMMAND akriti_python_tests)
endif()
# akriti_speed: memory and time on large files. The test is a small run that looks at how things grow.
add_executable(akriti_speed speed_test.cpp)
target_link_libraries(akriti_speed PRIVATE akriti::core)
if(TARGET akriti_render)
  target_link_libraries(akriti_speed PRIVATE akriti::render)
  target_compile_definitions(akriti_speed PRIVATE AKRITI_SPEED_RENDER)
endif()
add_test(NAME speed COMMAND akriti_speed --check)
# check3dm: compares Akriti's .3dm import and export with openNURBS's own reading of the
# same files (run it over openNURBS's example_files, which were saved by Rhino).
if(NOT CMAKE_CROSSCOMPILING AND TARGET OpenNURBS)
  add_executable(check3dm ${CMAKE_SOURCE_DIR}/tools/check3dm/check3dm.cpp)
  target_link_libraries(check3dm PRIVATE akriti::core OpenNURBS)
  if(UNIX)
    add_executable(audit3dm ${CMAKE_SOURCE_DIR}/tools/nurbs_audit/audit3dm.cpp)
    target_link_libraries(audit3dm PRIVATE akriti::core OpenNURBS)
    add_executable(audit_commands ${CMAKE_SOURCE_DIR}/tools/nurbs_audit/audit_commands.cpp)
    target_link_libraries(audit_commands PRIVATE akriti::core)
  endif()
endif()

# The command audit: every command run the way a person would, with what it should make measured.
file(GLOB AKRITI_AUDIT_SOURCES ${CMAKE_SOURCE_DIR}/tools/command_audit/*.cpp)
if(AKRITI_AUDIT_SOURCES)
  add_executable(command_audit EXCLUDE_FROM_ALL ${AKRITI_AUDIT_SOURCES})
  target_link_libraries(command_audit PRIVATE akriti::core)
endif()
# How the parts engine holds up on a very large model.
add_executable(parts_speed EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tools/parts_speed/parts_speed.cpp)
target_link_libraries(parts_speed PRIVATE akriti::core)
add_executable(command_smoke EXCLUDE_FROM_ALL ${PROJECT_SOURCE_DIR}/tools/command_smoke/smoke.cpp)
target_link_libraries(command_smoke PRIVATE akriti::core)

# The Sketch page's side of the AI tools, in node: no browser is needed. Skipped where there is no node.
find_program(AKRITI_NODE node)
if(AKRITI_NODE)
  add_test(NAME sketch_ai COMMAND ${AKRITI_NODE} --test ${CMAKE_CURRENT_SOURCE_DIR}/sketch_ai.test.mjs)
endif()
