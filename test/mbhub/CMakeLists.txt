#------------------------------------------------------------------------------
#    The MB-system:  CMakeLists.txt   26 December 2026
#
#    Copyright (c) 2026 by
#    Christian dos Santos Ferreira
#      MARUM
#      University of Bremen
#      Bremen Germany
#    David W. Caress (caress@mbari.org)
#      Monterey Bay Aquarium Research Institute
#      Moss Landing, California, USA
#    Dale N. Chayes
#      Center for Coastal and Ocean Mapping
#      University of New Hampshire
#      Durham, New Hampshire, USA
#
#    MB-System was created by Caress and Chayes in 1992 at the
#      Lamont-Doherty Earth Observatory
#      Columbia University
#      Palisades, NY 10964
#
#    See README.md file for copying and redistribution conditions.
#------------------------------------------------------------------------------

# Tests of mbhub: all without a visible window and without MB-System data. The scripts in
# scripts/ are those of the MB-System tutorial (github.com/dwcaress/MB-System-Tutorial).

if(APPLE)
  list(REMOVE_ITEM CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/build-utils")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)
find_package(Python3 COMPONENTS Interpreter)
find_program(BASH_PROGRAM bash)

add_executable(mbhub_core_test mbhub_core_test.cc)
target_link_libraries(mbhub_core_test PRIVATE mbhub-core)
add_test(NAME mbhub_core_test COMMAND mbhub_core_test)

add_executable(mbhub_ui_test mbhub_ui_test.cc)
target_link_libraries(mbhub_ui_test PRIVATE mbhub-ui)
add_test(NAME mbhub_ui_test COMMAND mbhub_ui_test ${CMAKE_CURRENT_SOURCE_DIR}/scripts/chapter1.txt)

# They run scripts; on Windows with the bash of the MB-System installer, without it they are skipped.
set(RUN_TEST mbhub_run_test mbhub_results_test mbhub_selection_test)
add_executable(mbhub_run_test mbhub_run_test.cc)
target_link_libraries(mbhub_run_test PRIVATE mbhub-core)
add_test(NAME mbhub_run_test COMMAND mbhub_run_test)
add_executable(mbhub_results_test mbhub_results_test.cc)
target_link_libraries(mbhub_results_test PRIVATE mbhub-ui)
add_test(NAME mbhub_results_test COMMAND mbhub_results_test)
add_executable(mbhub_selection_test mbhub_selection_test.cc)
target_link_libraries(mbhub_selection_test PRIVATE mbhub-ui)
add_test(NAME mbhub_selection_test COMMAND mbhub_selection_test)

add_executable(mbhub_stress_test mbhub_stress_test.cc)
target_link_libraries(mbhub_stress_test PRIVATE mbhub-ui)
set_target_properties(mbhub_stress_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
file(GLOB STRESS_SCRIPTS ${CMAKE_CURRENT_SOURCE_DIR}/scripts/*.txt ${CMAKE_CURRENT_SOURCE_DIR}/scripts/*.sh)
add_test(NAME mbhub_stress_runs COMMAND mbhub_stress_test runs 1 8)
add_test(NAME mbhub_stress_damage COMMAND mbhub_stress_test damage 1 5 ${STRESS_SCRIPTS})
add_test(NAME mbhub_stress_size COMMAND mbhub_stress_test size 1 200)
add_test(NAME mbhub_stress_flood COMMAND mbhub_stress_test flood 1 2)
add_test(NAME mbhub_stress_repeat COMMAND mbhub_stress_test repeat 1 40)
add_test(NAME mbhub_stress_soak COMMAND mbhub_stress_test soak 2 8 ${STRESS_SCRIPTS})
set(STRESS_TEST mbhub_stress_runs mbhub_stress_damage mbhub_stress_size mbhub_stress_flood mbhub_stress_repeat mbhub_stress_soak)

add_executable(mbhub_build_test mbhub_build_test.cc)
target_link_libraries(mbhub_build_test PRIVATE mbhub-ui)
add_test(NAME mbhub_build_test COMMAND mbhub_build_test)

add_executable(mbhub_random_test mbhub_random_test.cc)
target_link_libraries(mbhub_random_test PRIVATE mbhub-ui)
add_test(NAME mbhub_random_test COMMAND mbhub_random_test ${CMAKE_CURRENT_SOURCE_DIR}/scripts/chapter1.txt 1 4)

add_executable(mbhub_template_test mbhub_template_test.cc)
target_link_libraries(mbhub_template_test PRIVATE mbhub-ui)
add_test(NAME mbhub_template_test COMMAND mbhub_template_test)

add_executable(mbhub_edit_test mbhub_edit_test.cc)
target_link_libraries(mbhub_edit_test PRIVATE mbhub-core)
file(GLOB EDIT_SCRIPTS ${CMAKE_CURRENT_SOURCE_DIR}/scripts/*.txt ${CMAKE_CURRENT_SOURCE_DIR}/scripts/*.sh)
add_test(NAME mbhub_edit_test COMMAND mbhub_edit_test ${EDIT_SCRIPTS})

set(SCRIPT_TEST "")
if(UNIX AND Python3_FOUND AND BASH_PROGRAM)
  set(SCRIPT_TEST mbhub_script_test)
  add_test(NAME mbhub_script_test COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/mbhub_script_test.py
           $<TARGET_FILE:mbhub> ${BASH_PROGRAM} ${CMAKE_CURRENT_SOURCE_DIR}/scripts)
endif()
set_tests_properties(mbhub_core_test mbhub_ui_test ${RUN_TEST} mbhub_edit_test mbhub_build_test mbhub_random_test mbhub_template_test ${SCRIPT_TEST} ${STRESS_TEST} PROPERTIES TIMEOUT 120 ENVIRONMENT "QT_QPA_PLATFORM=offscreen;MBHUB_TEMPLATES=${CMAKE_CURRENT_BINARY_DIR}/no_own_templates;MBHUB_SETTINGS=${CMAKE_CURRENT_BINARY_DIR}/test_settings.ini")

set_tests_properties(${RUN_TEST} ${STRESS_TEST} PROPERTIES SKIP_RETURN_CODE 77)
if(WIN32) # starting a program takes much longer there
  set_tests_properties(${RUN_TEST} ${STRESS_TEST} mbhub_ui_test PROPERTIES TIMEOUT 400)
endif()

foreach(t mbhub_core_test mbhub_ui_test ${RUN_TEST} mbhub_build_test mbhub_random_test mbhub_template_test mbhub_edit_test)
  set_target_properties(${t} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
endforeach()
