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
    src/render/cjkfont.cpp
    src/render/terrain_draw.cpp
    src/render/mapasset.cpp
    src/render/texture.cpp
    src/render/basemap_resources.cpp
    src/ui/bigmap.cpp
    src/ui/minimap.cpp
    src/ui/perfpanel.cpp
    src/ui/settings.cpp src/ui/usermarks.cpp
    src/ui/trail.cpp
    src/ui/input.cpp
    src/ui/mousehook.cpp
    src/ui/gamewindow.cpp
    src/ui/configfile.cpp
    src/util/log.cpp
    src/util/symbols.cpp
    src/util/json.cpp
)

sn2_add_plugin(sn2minimap)
# The basemap is MSZIP-packed, and MSZIP has no decompressor in libz or in zlib:
# the only implementation that reads the frames the baker writes is the one behind
# CreateDecompressor/Decompress, which lives in cabinet.dll. See NOTES.md.
target_link_libraries(sn2minimap PRIVATE cabinet)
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

# --- trail test ------------------------------------------------------------
# The trail's two invisible failure modes: the distance gate swallowing the very
# first point (a stationary player then sees no trail at all), and the window
# being measured by point count instead of by age ("five minutes" quietly
# becoming twenty-five when you swim slowly). Neither shows up in a screenshot.
add_executable(test_trail tools/test_trail.cpp src/ui/trail.cpp)
target_include_directories(test_trail PRIVATE src)
target_link_options(test_trail PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME trail COMMAND test_trail)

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

# --- ceiling warning test --------------------------------------------------
# The disc can only draw the topmost terrain surface, so an overhang is
# indistinguishable from open water unless the map says which blocks are
# overhead. The rule is two comparisons and one colour blend, which is exactly
# the size of thing that gets a sign wrong; see tools/test_ceiling.cpp.
add_executable(test_ceiling tools/test_ceiling.cpp)
target_include_directories(test_ceiling PRIVATE src)
target_link_options(test_ceiling PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME ceiling COMMAND test_ceiling)

# --- terrain fill test -----------------------------------------------------
# The disc drew bare background behind the player after a long standstill: the
# ring walk finishes silently when it runs out of rings, and nothing restarted
# it. The rule is one comparison in a condition, which no screenshot and no
# existing test could catch; see tools/test_terrainfill.cpp.
add_executable(test_terrainfill tools/test_terrainfill.cpp)
target_include_directories(test_terrainfill PRIVATE src)
target_link_options(test_terrainfill PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME terrainfill COMMAND test_terrainfill)

# Same TerrainSampler tick and publication code as the DLL, with only the two
# engine-facing discovery and sampling functions replaced by a synthetic world.
add_executable(test_terrain_streaming tools/test_terrain_streaming.cpp src/game/terrain.cpp
    src/util/log.cpp src/util/symbols.cpp)
target_include_directories(test_terrain_streaming PRIVATE src sdk/include)
target_compile_definitions(test_terrain_streaming PRIVATE SN2MM_TEST_TERRAIN WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_options(test_terrain_streaming PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME terrain_streaming COMMAND test_terrain_streaming)

# --- map asset test --------------------------------------------------------
# assets/sn2map.bin is written by tools/bake_map.py and read by
# src/render/mapasset.cpp: two programs, two languages, one file format. Nothing
# makes them agree except this test, which parses the real shipped file. A
# mismatch here is a silently wrong map, not a crash, which is exactly the class
# of defect a screenshot does not reveal.
add_executable(test_mapasset tools/test_mapasset.cpp src/render/mapasset.cpp src/util/log.cpp)
target_include_directories(test_mapasset PRIVATE src sdk/include)
target_compile_definitions(test_mapasset PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
target_link_libraries(test_mapasset PRIVATE cabinet)
target_link_options(test_mapasset PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME mapasset COMMAND test_mapasset ${CMAKE_CURRENT_SOURCE_DIR}/assets/sn2map.bin)

# Exercise the real background decoder with a stand-in for the engine upload.
add_executable(test_basemap_resources tools/test_basemap_resources.cpp
    src/render/basemap_resources.cpp src/render/mapasset.cpp src/util/log.cpp)
target_include_directories(test_basemap_resources PRIVATE src sdk/include)
target_compile_definitions(test_basemap_resources PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
target_link_libraries(test_basemap_resources PRIVATE cabinet)
target_link_options(test_basemap_resources PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME basemap_resources
    COMMAND test_basemap_resources ${CMAKE_CURRENT_SOURCE_DIR}/assets/sn2map.bin)

# --- basemap merge test ----------------------------------------------------
# The fullscreen map covers the panel with merged rectangles, and the merge is
# the only thing standing between a 1600 px panel and ImGui's 16-bit index
# budget. Its failure mode is not a crash but a half-drawn map, which reads as a
# sampler bug; see tools/test_basemap.cpp for the properties that tell them
# apart. Header-only, so no game and no asset needed.
add_executable(test_basemap tools/test_basemap.cpp)
target_include_directories(test_basemap PRIVATE src)
target_link_options(test_basemap PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME basemap COMMAND test_basemap)

# The same merge, but against assets/sn2map.bin and a real fullscreen panel. The
# synthetic test cannot see the thing that broke: the rectangle count is a
# property of this raster's colour layout. Needs the asset, hence mapasset.cpp.
add_executable(test_basemap_asset
    tools/test_basemap_asset.cpp src/render/mapasset.cpp src/util/log.cpp)
target_include_directories(test_basemap_asset PRIVATE src sdk/include)
target_compile_definitions(test_basemap_asset PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
target_link_libraries(test_basemap_asset PRIVATE cabinet)
target_link_options(test_basemap_asset PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME basemap_asset
    COMMAND test_basemap_asset ${CMAKE_CURRENT_SOURCE_DIR}/assets/sn2map.bin)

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

# Check the Wiki standard map's coordinate convention against the full dump.
add_test(NAME wiki_fit COMMAND ${SN2MM_PYTHON}
    ${CMAKE_CURRENT_SOURCE_DIR}/tools/verify_wiki_fit.py)

# --- user mark test --------------------------------------------------------
# The mark file is the only state this mod writes. Its failure modes are all
# silent - a mark that drifts, a crash that eats the whole list, an index read
# out of bounds - so the properties are checked here rather than discovered in a
# save. Runs in a scratch directory, so it needs neither the game nor a save.
add_executable(test_usermarks tools/test_usermarks.cpp
    src/ui/usermarks.cpp
    src/util/log.cpp
)
target_include_directories(test_usermarks PRIVATE src sdk/include)
target_compile_definitions(test_usermarks PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
target_link_options(test_usermarks PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME usermarks COMMAND test_usermarks)

# The teammate layer's two silent failure modes: a dot pinned to the player's own
# arrow, or every teammate dropped. Neither is a crash and neither shows up on a
# single-player disc, so the rules are pinned here.
add_executable(test_markers tools/test_markers.cpp)
target_include_directories(test_markers PRIVATE src)
target_compile_definitions(test_markers PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
target_link_options(test_markers PRIVATE -static -static-libgcc -static-libstdc++)
add_test(NAME markers COMMAND test_markers)
