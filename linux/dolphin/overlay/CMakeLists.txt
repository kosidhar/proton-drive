cmake_minimum_required(VERSION 3.22) # Ubuntu 22.04's, for the Plasma 5 build
project(protondrive_overlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
add_compile_options(-Wall -Wextra -Wpedantic)
enable_testing()

# CMake learned CMAKE_COMPILE_WARNING_AS_ERROR in 3.24
if(CMAKE_COMPILE_WARNING_AS_ERROR AND CMAKE_VERSION VERSION_LESS 3.24)
    add_compile_options(-Werror)
endif()

# 6: Plasma 6 (Qt 6, KDE Frameworks 6), the default. 5: Plasma 5 (Qt 5, KDE Frameworks 5, #617).
set(QT_MAJOR_VERSION 6 CACHE STRING "The Qt and KDE Frameworks major version to build against: 6 or 5")
if(QT_MAJOR_VERSION STREQUAL "6")
    find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Test)
    find_package(KF6KIO 6.13 REQUIRED)
    find_package(KF6CoreAddons 6.13 REQUIRED)
elseif(QT_MAJOR_VERSION STREQUAL "5")
    find_package(Qt5 5.15 REQUIRED COMPONENTS Core Gui Network Test)
    find_package(KF5KIO 5.92 REQUIRED)
    find_package(KF5CoreAddons 5.92 REQUIRED)
else()
    message(FATAL_ERROR "QT_MAJOR_VERSION must be 6 or 5, not ${QT_MAJOR_VERSION}")
endif()
set(QT Qt${QT_MAJOR_VERSION})
# KOverlayIconPlugin is in KIOCore in KF6, and in KIOWidgets in KF5
if(QT_MAJOR_VERSION STREQUAL "6")
    set(OVERLAY_KIO KF6::KIOCore)
else()
    set(OVERLAY_KIO KF5::KIOWidgets)
endif()

# The logic (no KIO), which the plugin and the tests both link
add_library(protondrive_overlay_core STATIC)
target_sources(protondrive_overlay_core PRIVATE src/emblems.cpp src/emblems.h src/paths.cpp src/paths.h src/httpreply.cpp src/httpreply.h src/qt5compat.h src/logging.cpp src/logging.h src/daemonclient.cpp src/daemonclient.h src/overlaymodel.cpp src/overlaymodel.h)
target_include_directories(protondrive_overlay_core PUBLIC src)
target_link_libraries(protondrive_overlay_core PUBLIC ${QT}::Core ${QT}::Network)
set_target_properties(protondrive_overlay_core PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# The module Dolphin loads from kf6/overlayicon (kf5/overlayicon on Plasma 5)
add_library(protondrive_overlay MODULE src/plugin.cpp src/plugin.h)
set_target_properties(protondrive_overlay PROPERTIES PREFIX "" OUTPUT_NAME protondrive_overlay CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(protondrive_overlay PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}) # for the plugin metadata JSON
target_link_libraries(protondrive_overlay PRIVATE protondrive_overlay_core ${QT}::Gui ${OVERLAY_KIO} KF${QT_MAJOR_VERSION}::CoreAddons)

# add_overlay_test(name source): a test linked to the core, with the repo's linux/ folder as FIXTURES_DIR
function(add_overlay_test name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE protondrive_overlay_core ${QT}::Test ${QT}::Network)
    target_compile_definitions(${name} PRIVATE FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../..")
    add_test(NAME ${name} COMMAND ${name})
endfunction()

add_overlay_test(test_plugin_loads tests/test_plugin_loads.cpp)
target_link_libraries(test_plugin_loads PRIVATE ${OVERLAY_KIO} KF${QT_MAJOR_VERSION}::CoreAddons)
target_compile_definitions(test_plugin_loads PRIVATE PLUGIN_PATH="$<TARGET_FILE:protondrive_overlay>")
add_dependencies(test_plugin_loads protondrive_overlay)
target_sources(test_plugin_loads PRIVATE tests/fakedaemon.cpp tests/fakedaemon.h tests/failonwarning.h)

add_overlay_test(test_emblems tests/test_emblems.cpp)
add_overlay_test(test_paths tests/test_paths.cpp)
add_overlay_test(test_httpreply tests/test_httpreply.cpp)

# The fake daemon the client tests (and the plugin tests) talk to
add_overlay_test(test_daemonclient tests/test_daemonclient.cpp)
target_sources(test_daemonclient PRIVATE tests/fakedaemon.cpp tests/fakedaemon.h)
add_overlay_test(test_overlaymodel tests/test_overlaymodel.cpp)
target_sources(test_overlaymodel PRIVATE tests/fakedaemon.cpp tests/fakedaemon.h)
