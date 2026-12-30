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

# mbhub: the MB-System Central Hub, workflows of MB-System commands (CMake only, built
# with -DbuildQt6Tools=ON). Needs only Qt6 Widgets (in qtbase). As the other Qt6 tools it
# is two libraries, so that another program can use it, and a small program:
# mbhub-core reads the script and the command descriptions (Qt Core only),
# mbhub-ui holds the drawing and the windows.

# as in the other Qt6 tools: Qt's find_package(OpenGL) must not find the X11 Mesa libGL
if(APPLE)
  list(REMOVE_ITEM CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/build-utils")
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)

set(CMAKE_AUTOMOC ON)

add_library(mbhub-core STATIC hub_runner.cc hub_runner.h hub_script.cc hub_script.h hub_catalog.cc hub_catalog.h hub_workflow.cc hub_workflow.h hub_edit.cc hub_zones.cc hub_files.cc hub_files.h hub_selection.cc hub_selection.h hub_template.cc hub_template.h hub_folder.cc hub_folder.h hub_history.cc hub_history.h)
target_include_directories(mbhub-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(mbhub-core PUBLIC Qt6::Core)

add_library(mbhub-ui STATIC hub_add.cc hub_add.h hub_options.cc hub_options.h hub_output.cc hub_output.h hub_theme.cc hub_theme.h hub_results.cc hub_results.h hub_survey.cc hub_survey.h hub_tree.cc hub_tree.h hub_map.cc hub_map.h hub_canvas.cc hub_canvas.h hub_widget.cc hub_widget.h hub_window.cc hub_window.h hub_template_dialog.cc hub_template_dialog.h hub_start.cc hub_start.h)
target_link_libraries(mbhub-ui PUBLIC mbhub-core Qt6::Widgets)

# The version for the About window is read from mb_define.h here: including that header would need
# the XDR headers, and so more than Qt.
set(MB_DEFINE ${CMAKE_SOURCE_DIR}/src/mbio/mb_define.h)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${MB_DEFINE})
foreach(name MB_VERSION MB_VERSION_DATE)
  file(STRINGS ${MB_DEFINE} line REGEX "^#define ${name} \"")
  if(NOT line MATCHES "^#define ${name} \"([^\"]+)\"")
    message(FATAL_ERROR "mbhub: ${name} was not found in ${MB_DEFINE}")
  endif()
  set_property(SOURCE hub_window.cc APPEND PROPERTY COMPILE_DEFINITIONS "${name}=\"${CMAKE_MATCH_1}\"")
endforeach()

add_executable(mbhub mbhub.cc)
target_link_libraries(mbhub PRIVATE mbhub-ui)
set_target_properties(mbhub-core mbhub-ui mbhub PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)

# The command descriptions are built into the core library. After changes of options or man
# pages tools/make_options.py writes catalogue/options again; catalogue/described comes from
# tools/make_described.py, except for the few files that it names as written by hand.
file(GLOB MBHUB_CATALOGUE CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} catalogue/*/*.json catalogue/templates/*.sh)
qt_add_resources(mbhub-core mbhub_catalogue PREFIX /mbhub FILES ${MBHUB_CATALOGUE})

mb_qt_app_icon(mbhub mbhub "Workflows of MB-System commands: show, build and run processing scripts")

# mbhub-core and mbhub-ui are not installed: they are for programs of the same build
include(GNUInstallDirs)
install(TARGETS mbhub DESTINATION ${CMAKE_INSTALL_BINDIR})
