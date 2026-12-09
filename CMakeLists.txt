cmake_minimum_required(VERSION 3.20)
project(sn2minimap LANGUAGES C CXX)

# Standalone MinGW-w64 build. No Unreal, no MSVC, no external dependencies
# beyond the vendored MinHook.
#
#   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build
#
# Output: build/tbs.dll, which is dropped next to Subnautica2-Win64-Test.exe.

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# --- MinHook (vendored) ----------------------------------------------------
set(MINHOOK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/minhook")
add_library(minhook STATIC
    "${MINHOOK_DIR}/src/buffer.c"
    "${MINHOOK_DIR}/src/hook.c"
    "${MINHOOK_DIR}/src/trampoline.c"
    "${MINHOOK_DIR}/src/hde/hde32.c"
    "${MINHOOK_DIR}/src/hde/hde64.c"
)
target_include_directories(minhook PUBLIC "${MINHOOK_DIR}/include")
target_compile_definitions(minhook PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)

# --- the mod ---------------------------------------------------------------
add_library(sn2minimap SHARED
    src/dllmain.cpp
    src/hooks.cpp
    src/proxy.cpp
    src/game/game.cpp
    src/game/markers.cpp
    src/render/draw.cpp
    src/ui/minimap.cpp
    src/util/log.cpp
)

target_include_directories(sn2minimap PRIVATE src)
target_link_libraries(sn2minimap PRIVATE minhook)
target_compile_definitions(sn2minimap PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)

# The game directory will not contain libstdc++/libgcc/winpthread, so link them
# in statically. -s strips symbols: the result is a drop-in DLL, not a debug
# artefact.
target_link_options(sn2minimap PRIVATE -static -static-libgcc -static-libstdc++)

if(CMAKE_BUILD_TYPE STREQUAL "Release")
    target_compile_options(sn2minimap PRIVATE -O2 -s)
    target_link_options(sn2minimap PRIVATE -s)
endif()

# The DLL must be called tbs.dll to be picked up as a proxy.
set_target_properties(sn2minimap PROPERTIES
    PREFIX ""
    OUTPUT_NAME "tbs"
    SUFFIX ".dll"
)

# --- smoke test ------------------------------------------------------------
# Loads the built proxy outside the game and calls its export, so import or
# forwarding mistakes surface here instead of as a game crash.
add_executable(smoke_test tools/smoke_test.cpp)
target_compile_definitions(smoke_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
target_link_options(smoke_test PRIVATE -static -static-libgcc -static-libstdc++)
add_dependencies(smoke_test sn2minimap)

# --- geometry test ---------------------------------------------------------
# Header-only and dependency-free, so the disc-space math can be checked
# without the game running. It exists because that math was wrong once in a way
# a screenshot could not reveal: see NOTES.md.
enable_testing()
add_executable(test_geom tools/test_geom.cpp)
target_include_directories(test_geom PRIVATE src)
target_link_options(test_geom PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME geom COMMAND test_geom)
