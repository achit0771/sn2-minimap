cmake_minimum_required(VERSION 3.20)
project(sn2minimap LANGUAGES C CXX)

# SN2Loader plugin build. No Unreal, no MSVC, no vendored dependencies: the
# loader's SDK supplies the entry point, the hook manager and the draw callback
# (see sdk/, copied verbatim from tc1911/sn2-loader).
#
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#
# Output: build/sn2-minimap.dll, installed as mods/sn2-minimap/sn2-minimap.dll.
#
# The mod used to be a tbs.dll proxy that brought its own MinHook. Both are gone:
# a process gets one MinHook client, and the loader already is it. See
# src/plugin.cpp for what that changed.

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

include(${CMAKE_CURRENT_SOURCE_DIR}/sdk/cmake/sn2-plugin.cmake)

# --- the mod ---------------------------------------------------------------
add_library(sn2minimap SHARED
    src/plugin.cpp
    src/game/game.cpp
    src/game/markers.cpp
    src/game/terrain.cpp
    src/render/draw.cpp
    src/render/terrain_draw.cpp
    src/ui/minimap.cpp
    src/ui/settings.cpp
    src/ui/input.cpp
    src/ui/mousehook.cpp
    src/ui/gamewindow.cpp
    src/ui/configfile.cpp
    src/util/log.cpp
    src/util/symbols.cpp
    src/util/json.cpp
)

sn2_add_plugin(sn2minimap)
target_include_directories(sn2minimap PRIVATE src sdk/include)
# The loader's own build strips MinGW's exception personality and links
# -static-libgcc/-static-libstdc++, so a plugin built the same way loads into an
# image that has no libstdc++ anywhere. sn2_add_plugin does that.
set_target_properties(sn2minimap PROPERTIES OUTPUT_NAME "sn2-minimap")

# --- geometry test ---------------------------------------------------------
# Header-only and dependency-free, so the disc-space math can be checked
# without the game running. It exists because that math was wrong once in a way
# a screenshot could not reveal: see NOTES.md.
enable_testing()
add_executable(test_geom tools/test_geom.cpp)
target_include_directories(test_geom PRIVATE src)
target_link_options(test_geom PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME geom COMMAND test_geom)

# --- json test -------------------------------------------------------------
# The settings reader is the one place hand-typed text reaches the drawing code.
# Compiled with its real .cpp (not a header-only shim) so the test exercises the
# same translation unit the DLL ships.
add_executable(test_json tools/test_json.cpp src/util/json.cpp)
target_include_directories(test_json PRIVATE src)
target_link_options(test_json PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME json COMMAND test_json)

# --- palette test ----------------------------------------------------------
# The depth ramp draws rainbow bands if its channel arithmetic goes unsigned: the
# ramp darkens with depth, so every channel delta is negative and wraps. See
# tools/test_palette.cpp for why a screenshot did not reveal that.
add_executable(test_palette tools/test_palette.cpp)
target_include_directories(test_palette PRIVATE src)
target_link_options(test_palette PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME palette COMMAND test_palette)

# --- config file test ------------------------------------------------------
# The template the mod writes on first run is assembled by hand out of strings.
# If it does not parse, the settings feature is dead for every player on the very
# first launch, and no unit test of the parser would notice. This one uses the
# real configfile.cpp against the real file system, in a scratch directory: see
# tools/run_configfile_test.py, which copies the exe out before running it.
#
# It links the real log.cpp, which now also mirrors into the loader's log; that
# header include needs the SDK on the path even though no loader is present, and
# logSetApi(nullptr) is what makes the mirror a no-op here.
add_executable(test_configfile tools/test_configfile.cpp
    src/ui/configfile.cpp
    src/util/json.cpp
    src/util/log.cpp
)
target_include_directories(test_configfile PRIVATE src sdk/include)
target_compile_definitions(test_configfile PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
target_link_options(test_configfile PRIVATE -static -static-libgcc -static-libstdc++)
# ctest cannot run a .py directly on Windows: CreateProcess sees the shebang and
# fails with "inappropriate file type or format". The interpreter has to be named
# explicitly. A bare `python` may be the Microsoft Store stub, which silently
# does nothing, so prefer the runtime the rest of the tooling uses and only fall
# back to whatever is on PATH.
find_program(SN2MM_PYTHON
    NAMES python.exe
    HINTS "C:/Users/HP/.dsh/dsh-runtimes/dsh-primary-runtime/dependencies/python"
    DOC "Python used by the test wrappers")
add_test(NAME configfile COMMAND ${SN2MM_PYTHON}
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/run_configfile_test.py $<TARGET_FILE:test_configfile>
)
