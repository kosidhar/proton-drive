cmake_minimum_required(VERSION 3.25)
project(protondrive_overlay LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
add_compile_options(-Wall -Wextra -Wpedantic)
enable_testing()

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Test)
find_package(KF6KIO 6.13 REQUIRED)
find_package(KF6CoreAddons 6.13 REQUIRED)

# The logic (no KIO), which the plugin and the tests both link
add_library(protondrive_overlay_core STATIC)
target_sources(protondrive_overlay_core PRIVATE src/emblems.cpp src/emblems.h src/paths.cpp src/paths.h src/httpreply.cpp src/httpreply.h src/logging.cpp src/logging.h src/daemonclient.cpp src/daemonclient.h src/overlaymodel.cpp src/overlaymodel.h)
target_include_directories(protondrive_overlay_core PUBLIC src)
target_link_libraries(protondrive_overlay_core PUBLIC Qt6::Core Qt6::Network)
set_target_properties(protondrive_overlay_core PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)

# The module Dolphin loads from kf6/overlayicon
add_library(protondrive_overlay MODULE src/plugin.cpp src/plugin.h)
set_target_properties(protondrive_overlay PROPERTIES PREFIX "" OUTPUT_NAME protondrive_overlay CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
target_include_directories(protondrive_overlay PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}) # for the plugin metadata JSON
target_link_libraries(protondrive_overlay PRIVATE protondrive_overlay_core Qt6::Gui KF6::KIOCore KF6::CoreAddons)

# add_overlay_test(name source): a test linked to the core, with the repo's linux/ folder as FIXTURES_DIR
function(add_overlay_test name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE protondrive_overlay_core Qt6::Test Qt6::Network)
    target_compile_definitions(${name} PRIVATE FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../..")
    add_test(NAME ${name} COMMAND ${name})
endfunction()

add_overlay_test(test_plugin_loads tests/test_plugin_loads.cpp)
target_link_libraries(test_plugin_loads PRIVATE KF6::KIOCore KF6::CoreAddons)
target_compile_definitions(test_plugin_loads PRIVATE PLUGIN_PATH="$<TARGET_FILE:protondrive_overlay>")
add_dependencies(test_plugin_loads protondrive_overlay)
target_sources(test_plugin_loads PRIVATE tests/fakedaemon.cpp tests/fakedaemon.h)

add_overlay_test(test_emblems tests/test_emblems.cpp)
add_overlay_test(test_paths tests/test_paths.cpp)
add_overlay_test(test_httpreply tests/test_httpreply.cpp)

# The fake daemon the client tests (and the plugin tests) talk to
add_overlay_test(test_daemonclient tests/test_daemonclient.cpp)
target_sources(test_daemonclient PRIVATE tests/fakedaemon.cpp tests/fakedaemon.h)
add_overlay_test(test_overlaymodel tests/test_overlaymodel.cpp)
target_sources(test_overlaymodel PRIVATE tests/fakedaemon.cpp tests/fakedaemon.h)
