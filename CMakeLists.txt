cmake_minimum_required(VERSION 3.20)
project(lantern VERSION 0.8.0 LANGUAGES CXX C)

# Validate the selected native ABI before looking for platform dependencies.
include(cmake/WickHostBits.cmake)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(LUA REQUIRED lua)

# Distribution builds link Lua statically (one fewer dylib to bundle).
option(LANTERN_STATIC_LUA "Link Lua as a static library" OFF)
if(LANTERN_STATIC_LUA)
    find_library(LUA_STATIC liblua.a PATHS ${LUA_LIBRARY_DIRS} REQUIRED)
    set(LUA_LINK ${LUA_STATIC})
else()
    set(LUA_LINK ${LUA_LIBRARIES})
endif()

# The engine proper — what C/C++ games link against (include/lantern.h).
add_library(lantern_core STATIC
    src/engine.cpp
    src/gfx.cpp
    src/obj.cpp
    src/audio.cpp
    src/platform_sdl.cpp)
target_include_directories(lantern_core
    PUBLIC include
    PRIVATE ${SDL2_INCLUDE_DIRS})
target_link_directories(lantern_core PUBLIC ${SDL2_LIBRARY_DIRS})
target_link_libraries(lantern_core PUBLIC ${SDL2_LIBRARIES})
if(APPLE)
    target_link_libraries(lantern_core PUBLIC "-framework ImageIO" "-framework CoreGraphics" "-framework CoreFoundation")
endif()
target_compile_options(lantern_core PRIVATE -Wall -Wextra)

# wick — lantern's own scripting language (compiler + VM, no dependencies).
add_library(wick STATIC
    wick/wick_front.cpp
    wick/wick_vm.cpp)
target_include_directories(wick PUBLIC wick)
target_compile_definitions(wick PUBLIC WICK_HOST_BITS=${WICK_HOST_BITS})
target_compile_options(wick PRIVATE -Wall -Wextra)

# The bundled host: `lantern <game_dir | game.lant>` runs main.wick if
# present, else main.lua; .lant packages extract to a temp dir first.
add_executable(lantern src/main.cpp src/wick_host.cpp src/package.cpp
                       src/path_sandbox.cpp)
target_include_directories(lantern PRIVATE ${LUA_INCLUDE_DIRS})
target_link_directories(lantern PRIVATE ${LUA_LIBRARY_DIRS})
target_link_libraries(lantern lantern_core wick ${LUA_LINK})
target_compile_options(lantern PRIVATE -Wall -Wextra)

# Pure-C sample game — proves the ABI compiles and links from C.
add_executable(lantern_hello_c games/hello_c/main.c)
set_target_properties(lantern_hello_c PROPERTIES C_STANDARD 99)
target_link_libraries(lantern_hello_c lantern_core)
target_compile_options(lantern_hello_c PRIVATE -Wall -Wextra)

# Touch demo — C game shared with the iOS app (its host drives the same
# touchdemo_* functions from a display-link loop).
add_executable(lantern_touchdemo games/touchdemo/main.c)
set_target_properties(lantern_touchdemo PROPERTIES C_STANDARD 99)
target_link_libraries(lantern_touchdemo lantern_core)
target_compile_options(lantern_touchdemo PRIVATE -Wall -Wextra)

# ABI-level touch test: injects SDL events, asserts mapping + edges.
enable_testing()
add_executable(wick_bits_test tests/wick_bits_test.cpp)
target_link_libraries(wick_bits_test wick)
add_test(NAME wick_bits COMMAND wick_bits_test)
add_executable(lantern_touch_test tests/touch_test.c)
set_target_properties(lantern_touch_test PROPERTIES C_STANDARD 99)
target_include_directories(lantern_touch_test PRIVATE ${SDL2_INCLUDE_DIRS})
target_link_libraries(lantern_touch_test lantern_core)
add_test(NAME touch COMMAND lantern_touch_test)

# Real SDL event/backend + C ABI + Wick pointer checks. The dummy video and
# audio drivers make this deterministic; this is not native cursor visual QA.
add_executable(lantern_pointer_test tests/pointer_test.cpp src/path_sandbox.cpp)
target_include_directories(lantern_pointer_test PRIVATE src ${SDL2_INCLUDE_DIRS})
target_link_libraries(lantern_pointer_test lantern_core wick)
target_compile_options(lantern_pointer_test PRIVATE -Wall -Wextra)
add_test(NAME pointer COMMAND lantern_pointer_test)
set_tests_properties(touch pointer PROPERTIES TIMEOUT 20 LABELS input
    ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SDL_RENDER_DRIVER=software")

# wick language suite: semantics assertions + must-fail-to-compile cases.
add_test(NAME wick COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/wick_test.sh
                                $<TARGET_FILE:lantern>)

# The store packager: `lantern_pack <game_dir> <out.lant>`.
add_executable(lantern_pack tools/pack_main.cpp src/package.cpp)
target_compile_options(lantern_pack PRIVATE -Wall -Wextra)

# .lant round trip: packed game renders byte-identical to its folder, and
# a corrupted package is refused.
add_test(NAME package
         COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/package_test.sh
                      $<TARGET_FILE:lantern> $<TARGET_FILE:lantern_pack>
                      ${CMAKE_CURRENT_SOURCE_DIR})

# load_* path sandbox: .. and absolute paths must be refused by the host.
add_test(NAME path_sandbox
         COMMAND bash ${CMAKE_CURRENT_SOURCE_DIR}/tests/path_sandbox_test.sh
                      $<TARGET_FILE:lantern>)

# Pure filesystem checks also compile on Windows without POSIX shell fixtures.
add_executable(lantern_path_portability_test tests/path_portability_test.cpp
    src/package.cpp src/path_sandbox.cpp)
target_include_directories(lantern_path_portability_test PRIVATE src)
target_compile_options(lantern_path_portability_test PRIVATE -Wall -Wextra)
add_test(NAME path_portability COMMAND lantern_path_portability_test
    ${CMAKE_CURRENT_BINARY_DIR}/path-portability-fixtures)
set_tests_properties(path_portability PROPERTIES TIMEOUT 15)


# Run the release example through the real host, including its flag assertions.
add_test(NAME wick_bitlab COMMAND ${CMAKE_COMMAND} -E env
    LANTERN_FIXED_DT=1 LANTERN_SHOT_FRAME=2
    LANTERN_SHOT=${CMAKE_CURRENT_BINARY_DIR}/bitlab
    $<TARGET_FILE:lantern> ${CMAKE_CURRENT_SOURCE_DIR}/games/bitlab)

# CPU renderer checks replace OS presentation/input with deterministic stubs.
# The fixtures are generated in bounded temporary directories under the build.
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_test(NAME mouse_lua
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/mouse_lua_test.py
        --binary $<TARGET_FILE:lantern> --scratch ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(mouse_lua PROPERTIES TIMEOUT 45 LABELS input)
add_executable(lantern_native_frame_stats_test tests/native_frame_stats_test.cpp)
target_include_directories(lantern_native_frame_stats_test PRIVATE src)
target_compile_options(lantern_native_frame_stats_test PRIVATE -Wall -Wextra)
add_test(NAME native_frame_stats COMMAND lantern_native_frame_stats_test)
add_executable(lantern_native_validation_test tests/native_validation_test.cpp)
target_include_directories(lantern_native_validation_test PRIVATE src)
target_link_libraries(lantern_native_validation_test lantern_core)
target_compile_options(lantern_native_validation_test PRIVATE -Wall -Wextra)
add_test(NAME native_validation_sdl
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/native_validation_test.py
        --binary $<TARGET_FILE:lantern_native_validation_test>
        --host $<TARGET_FILE:lantern>
        --stats-probe $<TARGET_FILE:lantern_native_frame_stats_test>
        --scratch ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(native_frame_stats native_validation_sdl PROPERTIES TIMEOUT 60 LABELS validation)
find_package(Threads REQUIRED)
target_link_libraries(lantern_core PUBLIC Threads::Threads)
add_executable(lantern_hd_renderer_test tests/lantern-hd-renderer.cpp)
target_include_directories(lantern_hd_renderer_test PRIVATE src)
target_link_libraries(lantern_hd_renderer_test lantern_core)
target_compile_options(lantern_hd_renderer_test PRIVATE -Wall -Wextra)
add_executable(lantern_painted_alpha_test tests/lantern-painted-alpha.cpp)
# Includes the real gfx.cpp once to inspect its internal loader/sampler without
# adding any public renderer ABI. The normal host still links lantern_core.
target_include_directories(lantern_painted_alpha_test PRIVATE src)
target_compile_options(lantern_painted_alpha_test PRIVATE -Wall -Wextra)
target_link_libraries(lantern_painted_alpha_test PRIVATE Threads::Threads)
add_test(NAME renderer_hd
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/renderer_test.py
        --kind hd --binary $<TARGET_FILE:lantern_hd_renderer_test>
        --scratch ${CMAKE_CURRENT_BINARY_DIR})
add_test(NAME renderer_painted_alpha
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/renderer_test.py
        --kind painted_alpha --binary $<TARGET_FILE:lantern_painted_alpha_test>
        --scratch ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(renderer_hd renderer_painted_alpha PROPERTIES TIMEOUT 90 LABELS renderer)
add_executable(lantern_native_renderer_test tests/native_renderer_test.cpp)
target_include_directories(lantern_native_renderer_test PRIVATE src)
target_link_libraries(lantern_native_renderer_test lantern_core)
target_compile_options(lantern_native_renderer_test PRIVATE -Wall -Wextra)
add_test(NAME renderer_native COMMAND lantern_native_renderer_test)
set_tests_properties(renderer_native PROPERTIES TIMEOUT 60 LABELS renderer)
add_executable(lantern_axis_renderer_test tests/axis_renderer_test.cpp)
target_include_directories(lantern_axis_renderer_test PRIVATE src)
target_compile_options(lantern_axis_renderer_test PRIVATE -Wall -Wextra)
target_link_libraries(lantern_axis_renderer_test PRIVATE Threads::Threads)
add_test(NAME renderer_axis
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/renderer_test.py
        --kind axis --binary $<TARGET_FILE:lantern_axis_renderer_test>
        --scratch ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(renderer_axis PROPERTIES TIMEOUT 90 LABELS renderer)
add_executable(lantern_painted_compositor_test tests/painted_compositor_test.cpp)
target_include_directories(lantern_painted_compositor_test PRIVATE src)
target_link_libraries(lantern_painted_compositor_test PRIVATE Threads::Threads)
target_compile_options(lantern_painted_compositor_test PRIVATE -Wall -Wextra)
add_test(NAME renderer_painted_compositor
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/painted_compositor_test.py
        --binary $<TARGET_FILE:lantern_painted_compositor_test>
        --scratch ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(renderer_painted_compositor PROPERTIES TIMEOUT 90 LABELS renderer)

# Compile-only API and CLI checks do not initialize SDL/audio or execute Wick.
add_executable(wick_host_header_test tests/wick_host_header_test.cpp)
target_compile_options(wick_host_header_test PRIVATE -Wall -Wextra)
add_test(NAME wick_host_header COMMAND wick_host_header_test)
add_executable(wick_check_test tests/wick_check_test.cpp)
target_link_libraries(wick_check_test wick)
target_compile_options(wick_check_test PRIVATE -Wall -Wextra)
add_test(NAME wick_check_api COMMAND wick_check_test)
add_test(NAME wick_check_cli
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_cli_test.py
        --binary $<TARGET_FILE:lantern> --scratch ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(wick_check_api wick_check_cli PROPERTIES TIMEOUT 30 LABELS check)

# Native width, standalone embed-header and non-executing build-info contract.
add_executable(wick_host_bits_test tests/wick_host_bits_test.cpp)
target_link_libraries(wick_host_bits_test wick)
target_compile_definitions(wick_host_bits_test PRIVATE
    WICK_TEST_EXPECTED_HOST_BITS=${WICK_HOST_BITS})
target_compile_options(wick_host_bits_test PRIVATE -Wall -Wextra)
add_test(NAME wick_host_bits
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/host_bits_test.py
        --binary $<TARGET_FILE:lantern> --probe $<TARGET_FILE:wick_host_bits_test>
        --source ${CMAKE_CURRENT_SOURCE_DIR} --scratch ${CMAKE_CURRENT_BINARY_DIR}
        --cmake ${CMAKE_COMMAND} --cache ${CMAKE_CURRENT_BINARY_DIR}/CMakeCache.txt)
set_tests_properties(wick_host_bits PROPERTIES TIMEOUT 90 LABELS host)

# Native audio signal/loader tests use the real mixer, ABI and Wick registry,
# replacing only the OS backend. No SDL window/audio device or AI media needed.
add_executable(lantern_native_audio_test tests/native_audio_test.cpp src/path_sandbox.cpp)
target_link_libraries(lantern_native_audio_test lantern_core wick)
target_compile_options(lantern_native_audio_test PRIVATE -Wall -Wextra)
add_test(NAME native_audio COMMAND lantern_native_audio_test ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(native_audio PROPERTIES TIMEOUT 30 LABELS audio)

# Frame telemetry serialization and grounded-input checks need no OS backend.
add_executable(lantern_frame_scene_test tests/frame_scene_test.cpp src/gfx.cpp)
target_include_directories(lantern_frame_scene_test PRIVATE src)
target_link_libraries(lantern_frame_scene_test PRIVATE Threads::Threads)
target_compile_options(lantern_frame_scene_test PRIVATE -Wall -Wextra)
add_test(NAME frame_scene
    COMMAND ${Python3_EXECUTABLE} -B ${CMAKE_CURRENT_SOURCE_DIR}/tests/frame_scene_test.py
        --binary $<TARGET_FILE:lantern_frame_scene_test> --scratch ${CMAKE_CURRENT_BINARY_DIR})
set_tests_properties(frame_scene PROPERTIES TIMEOUT 60 LABELS renderer)

# Lantern 1.3 Motion Core + Lantern 1.4 Skeleton Skinning + Wick 0.8 extern (Native & WASM).
add_executable(lantern_motion_ext_test tests/motion_ext_test.cpp)
target_include_directories(lantern_motion_ext_test PRIVATE include src wick)
target_link_libraries(lantern_motion_ext_test lantern_core wick)
target_compile_options(lantern_motion_ext_test PRIVATE -Wall -Wextra)
add_test(NAME motion_ext COMMAND lantern_motion_ext_test)
set_tests_properties(motion_ext PROPERTIES TIMEOUT 20 LABELS motion)
