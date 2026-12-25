cmake_minimum_required(VERSION 3.24)
project(Orbit VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)

option(ORBIT_BUILD_APP "Build the Orbit graphical application" ON)
option(ORBIT_BUILD_TSAN_CONTROLS "Build standalone ThreadSanitizer controls" OFF)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Test)
if(ORBIT_BUILD_APP)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Gui Qml Quick QuickControls2)
endif()

qt_standard_project_setup(REQUIRES 6.5)
if(ORBIT_BUILD_APP)
    qt_policy(SET QTP0004 NEW)
endif()

add_library(orbit_filesystem
    src/filesystem/directory_model.cpp
    src/filesystem/directory_model.h
)
target_link_libraries(orbit_filesystem PUBLIC Qt6::Core)
target_include_directories(orbit_filesystem PUBLIC src)

# Standalone control for matched physical GPU measurements.
if(ORBIT_BUILD_APP)
    add_executable(orbit_quick_pacing_control EXCLUDE_FROM_ALL tools/qt_quick_pacing_control.cpp)
    target_link_libraries(orbit_quick_pacing_control PRIVATE Qt6::Gui Qt6::Quick)
endif()

add_executable(orbit_memory_benchmark EXCLUDE_FROM_ALL tools/measure_directory_memory.cpp)
target_link_libraries(orbit_memory_benchmark PRIVATE orbit_filesystem)

if(ORBIT_BUILD_APP)
    add_executable(orbit src/app/main.cpp)
    target_compile_definitions(orbit PRIVATE ORBIT_VERSION="${PROJECT_VERSION}")
    qt_add_qml_module(orbit
        URI Orbit
        VERSION 0.1
        QML_FILES qml/Main.qml
    )
    target_link_libraries(orbit PRIVATE orbit_filesystem Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(orbit_targets orbit_filesystem)
    if(ORBIT_BUILD_APP)
        list(APPEND orbit_targets orbit)
    endif()
    foreach(target IN LISTS orbit_targets)
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion)
    endforeach()
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME thermal_guard_tests COMMAND ${Python3_EXECUTABLE} -B -m unittest discover -s tests/tools)
        set_tests_properties(thermal_guard_tests PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    add_executable(orbit_filesystem_tests tests/filesystem/directory_model_test.cpp)
    target_link_libraries(orbit_filesystem_tests PRIVATE orbit_filesystem Qt6::Test)
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(orbit_filesystem_tests PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion)
    endif()
    add_test(NAME orbit_filesystem_tests COMMAND orbit_filesystem_tests)
    if(ORBIT_BUILD_APP)
        add_test(NAME orbit_smoke_test COMMAND orbit --smoke-test)
        set_tests_properties(orbit_smoke_test PROPERTIES
            ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
            ENVIRONMENT_MODIFICATION "DISPLAY=unset:;WAYLAND_DISPLAY=unset:;WAYLAND_SOCKET=unset:;XDG_RUNTIME_DIR=unset:;NIRI_SOCKET=unset:;SWAYSOCK=unset:;HYPRLAND_INSTANCE_SIGNATURE=unset:;QT_QPA_PLATFORMTHEME=unset:;QT_QPA_PLATFORMTHEME_QT6=unset:;QT_PLUGIN_PATH=unset:;QT_QPA_GENERIC_PLUGINS=unset:")
    endif()
endif()

if(ORBIT_BUILD_TSAN_CONTROLS)
    add_executable(orbit_tsan_controls tools/tsan_controls.cpp)
    target_link_libraries(orbit_tsan_controls PRIVATE Qt6::Core)
    if(ORBIT_BUILD_APP)
        add_executable(orbit_quick_lifecycle_control tools/qt_quick_lifecycle_control.cpp)
        target_link_libraries(orbit_quick_lifecycle_control PRIVATE Qt6::Gui Qt6::Quick)
    endif()
endif()
