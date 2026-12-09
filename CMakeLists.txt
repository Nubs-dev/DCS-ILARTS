cmake_minimum_required(VERSION 3.24)
project(ILARTS LANGUAGES CXX RC)

if(NOT WIN32)
  message(FATAL_ERROR "ILARTS must be built for Windows.")
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "ILARTS must be built for x64 (DCS is 64-bit). Use -A x64.")
endif()

# Static CRT: the DLL carries its own runtime and does not depend on whichever
# VC++ redistributable DCS happens to ship or load.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
# Record only the PDB's file name in the binaries, not the build folder's full path (which holds the user name).
add_link_options(/PDBALTPATH:%_PDB%)

# The release version: SETTINGS > Installation > Version, the DLL's version string (dcs.log) and each file's
# version resource (src/version.rc). Not named ILARTS_VERSION: project(ILARTS) sets that one, empty.
# deploy/package.ps1 refuses a build whose version differs from its -Version:
#   cmake -S . -B build -A x64 "-DDCS_ILARTS_VERSION=1.0.27"   (the quotes: PowerShell splits it at the dot otherwise)
set(DCS_ILARTS_VERSION "0.0.0" CACHE STRING "DCS ILARTS version, numbers and dots (0.0.0: a development build)")
if(NOT DCS_ILARTS_VERSION MATCHES "^[0-9]+(\\.[0-9]+)*$")
  message(FATAL_ERROR "DCS_ILARTS_VERSION must be numbers and dots: ${DCS_ILARTS_VERSION}")
endif()
string(REPLACE "." ";" _ilarts_v "${DCS_ILARTS_VERSION}")
list(LENGTH _ilarts_v _ilarts_n)
if(_ilarts_n GREATER 4)
  message(FATAL_ERROR "DCS_ILARTS_VERSION has more than four numbers: ${DCS_ILARTS_VERSION}")
endif()
foreach(_p IN LISTS _ilarts_v)
  if(_p GREATER 65535)
    message(FATAL_ERROR "DCS_ILARTS_VERSION numbers must be 65535 or less: ${DCS_ILARTS_VERSION}")
  endif()
endforeach()
while(_ilarts_n LESS 4)
  list(APPEND _ilarts_v 0)
  math(EXPR _ilarts_n "${_ilarts_n} + 1")
endwhile()
string(REPLACE ";" "," ILARTS_VERSION_BIN "${_ilarts_v}")
set(ILARTS_VERSION_STR "${DCS_ILARTS_VERSION}")
configure_file(src/version.h.in ${CMAKE_BINARY_DIR}/generated/ilarts_version.h @ONLY)
include_directories(${CMAKE_BINARY_DIR}/generated)

add_library(ILARTS SHARED src/common.cpp src/diagnostic.cpp src/engine.cpp src/capture.cpp src/share.cpp src/render_callback.cpp src/mfd.cpp src/lso_camera.cpp src/plat_ui.cpp src/clouds_probe.cpp src/plat_origin.cpp src/origin_split.cpp src/own_canopy.cpp src/night_sky.cpp src/rain.cpp src/map_objects.cpp
    src/ship_trace.cpp src/memscan.cpp src/hullscan.cpp src/hull_refresh.cpp src/plat_cam.cpp src/compat.cpp src/dcs_build.cpp
    src/extra_cams.cpp src/bench.cpp src/frame_pace.cpp src/arresting_wires.cpp src/probe.cpp src/ILARTS.rc)
target_compile_features(ILARTS PRIVATE cxx_std_17)
target_compile_definitions(ILARTS PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(ILARTS PRIVATE /W4 /permissive- /EHsc /Zi)
# Generate a PDB in Release too, so crash dumps from inside DCS can be symbolised.
target_link_options(ILARTS PRIVATE /DEBUG /OPT:REF /OPT:ICF)
target_link_libraries(ILARTS PRIVATE version)
set_target_properties(ILARTS PROPERTIES OUTPUT_NAME "ILARTS")

# The viewer (ILARTS.exe): shows the shared PLAT / LSO screens, records video (runs outside DCS).
# viewer/ILARTS.rc: the icons (assets/, built by tools/make_icon.py).
add_executable(lso_viewer WIN32 viewer/lso_viewer.cpp viewer/ILARTS.rc)
target_compile_features(lso_viewer PRIVATE cxx_std_17)
target_compile_definitions(lso_viewer PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(lso_viewer PRIVATE /W4 /permissive- /EHsc)
target_link_libraries(lso_viewer PRIVATE d3d11 dxgi d3dcompiler shell32 gdi32 user32 ole32 windowscodecs mfplat mf mfreadwrite mfuuid dwmapi ws2_32 oleaut32
    dcomp shlwapi advapi32 version winhttp bcrypt wintrust crypt32 ${CMAKE_SOURCE_DIR}/third_party/webview2/build/native/x64/WebView2LoaderStatic.lib)
# The console interface: WebView2 SDK headers (third_party/webview2, Microsoft.Web.WebView2 NuGet package, BSD
# licence) and the page itself, copied next to the executable.
target_include_directories(lso_viewer PRIVATE third_party/webview2/build/native/include)
add_custom_command(TARGET lso_viewer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:lso_viewer>/ui/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${CMAKE_SOURCE_DIR}/ui/index.html ${CMAKE_SOURCE_DIR}/ui/ilarts-console.js $<TARGET_FILE_DIR:lso_viewer>/ui
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/ui/fonts $<TARGET_FILE_DIR:lso_viewer>/ui/fonts)
set_target_properties(lso_viewer PROPERTIES OUTPUT_NAME "ILARTS")

# Spout senders (viewer/spout_out.h): the Spout2 SDK's SpoutDX (third_party/spout, BSD licence) and the wrapper,
# compiled without UNICODE as Spout expects.
add_library(spout_out STATIC viewer/spout_out.cpp third_party/spout/SpoutDX.cpp third_party/spout/SpoutDirectX.cpp
    third_party/spout/SpoutSenderNames.cpp third_party/spout/SpoutFrameCount.cpp third_party/spout/SpoutCopy.cpp
    third_party/spout/SpoutUtils.cpp third_party/spout/SpoutSharedMemory.cpp)
target_compile_features(spout_out PRIVATE cxx_std_17)
target_compile_definitions(spout_out PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
target_compile_options(spout_out PRIVATE /W0 /EHsc)
target_include_directories(spout_out PRIVATE third_party/spout)
target_link_libraries(spout_out PRIVATE d3d11 dxgi winmm shell32 advapi32 version comctl32 shlwapi)
target_link_libraries(lso_viewer PRIVATE spout_out)

# The virtual cameras (ILARTSCam.dll, vcam/): a media source per camera for Windows' camera service; registered by
# "ILARTS.exe --install-cameras" (admin).
add_library(ilarts_cam SHARED vcam/ilarts_cam.cpp vcam/ilarts_cam.def vcam/ilarts_cam.rc)
target_compile_features(ilarts_cam PRIVATE cxx_std_17)
target_compile_definitions(ilarts_cam PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(ilarts_cam PRIVATE /W4 /permissive- /EHsc)
target_link_libraries(ilarts_cam PRIVATE mfplat mfuuid mfsensorgroup ole32 advapi32)
set_target_properties(ilarts_cam PROPERTIES OUTPUT_NAME "ILARTSCam")

# Offline self-test of the sharing mechanism (no DCS).
add_executable(share_selftest tools/share_selftest.cpp)
target_compile_features(share_selftest PRIVATE cxx_std_17)
target_compile_definitions(share_selftest PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(share_selftest PRIVATE d3d11 dxgi)

# Offline test of the night-sky (stars in ILARTS's views) wrappers and patches (no DCS code runs; never deployed).
add_executable(night_sky_test tools/night_sky_test.cpp src/night_sky.cpp src/dcs_build.cpp)
target_compile_features(night_sky_test PRIVATE cxx_std_17)
target_compile_definitions(night_sky_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX NIGHT_SKY_TEST)
target_compile_options(night_sky_test PRIVATE /W4 /permissive- /EHsc)
target_link_libraries(night_sky_test PRIVATE version)

# Offline test of the session log files (names, pruning, rotation; never deployed).
add_executable(log_test tools/log_test.cpp src/common.cpp)
target_compile_features(log_test PRIVATE cxx_std_17)
target_compile_definitions(log_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(log_test PRIVATE /W4 /permissive- /EHsc)
target_link_libraries(log_test PRIVATE version)

# Offline test of the frame pacing report (FRAMEPACE lines; never deployed).
add_executable(frame_pace_test tools/frame_pace_test.cpp src/frame_pace.cpp)
target_compile_features(frame_pace_test PRIVATE cxx_std_17)
target_compile_definitions(frame_pace_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(frame_pace_test PRIVATE /W4 /permissive- /EHsc)

# Offline test of the overhead break tracking (simulated Case I flights past the island camera; never deployed).
add_executable(break_track_test tools/break_track_test.cpp)
target_compile_features(break_track_test PRIVATE cxx_std_17)
target_compile_definitions(break_track_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(break_track_test PRIVATE /W4 /permissive- /EHsc)

# Offline test of the arresting wire state (which wire is out of the ready position; never deployed).
add_executable(wires_test tools/wires_test.cpp src/arresting_wires.cpp)
target_compile_features(wires_test PRIVATE cxx_std_17)
target_compile_definitions(wires_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(wires_test PRIVATE /W4 /permissive- /EHsc)

# Offline test of hook sections in DCS's own Lua (hook_test <DCS folder> <hook> tools/hook_*_test.lua; never deployed).
add_executable(hook_test tools/hook_test.cpp)
target_compile_features(hook_test PRIVATE cxx_std_17)
target_compile_definitions(hook_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(hook_test PRIVATE /W4 /permissive- /EHsc)

# Offline test of the rain / snow wrapper (cameraVel per ILARTS view) and its patch (no DCS code runs; never deployed).
add_executable(rain_test tools/rain_test.cpp src/rain.cpp src/night_sky.cpp src/dcs_build.cpp)
target_compile_features(rain_test PRIVATE cxx_std_17)
target_compile_definitions(rain_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX RAIN_TEST)
target_compile_options(rain_test PRIVATE /W4 /permissive- /EHsc)
target_link_libraries(rain_test PRIVATE version)

# Offline test of the own-canopy wrappers and patches (no DCS code runs; never deployed).
add_executable(own_canopy_test tools/own_canopy_test.cpp src/own_canopy.cpp src/arresting_wires.cpp src/dcs_build.cpp)
target_compile_features(own_canopy_test PRIVATE cxx_std_17)
target_compile_definitions(own_canopy_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX OWN_CANOPY_TEST)
target_compile_options(own_canopy_test PRIVATE /W4 /permissive- /EHsc)
target_link_libraries(own_canopy_test PRIVATE version)

# Offline test of the PLAT UI state search (src/plat_ui.cpp) with real Lua states from DCS's lua.dll (never deployed).
add_executable(plat_ui_test tools/plat_ui_test.cpp src/plat_ui.cpp)
target_compile_features(plat_ui_test PRIVATE cxx_std_17)
target_compile_definitions(plat_ui_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX PLAT_UI_TEST)
target_compile_options(plat_ui_test PRIVATE /W4 /permissive- /EHsc)

# Offline test of the per-object origin split (no DCS code runs; never deployed).
add_executable(origin_split_test tools/origin_split_test.cpp src/origin_split.cpp src/dcs_build.cpp)
target_compile_features(origin_split_test PRIVATE cxx_std_17)
target_compile_definitions(origin_split_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX ORIGIN_SPLIT_TEST)
target_compile_options(origin_split_test PRIVATE /W4 /permissive- /EHsc)
target_link_libraries(origin_split_test PRIVATE version)

# Offline test of the DCS compatibility check and the per-build address table: maps the installed DCS's modules and
# compares them with every supported build's fingerprints (never deployed).
add_executable(compat_test tools/compat_test.cpp src/compat.cpp src/dcs_build.cpp src/map_objects.cpp src/hull_refresh.cpp)
target_compile_features(compat_test PRIVATE cxx_std_17)
target_compile_definitions(compat_test PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX COMPAT_TEST)
target_compile_options(compat_test PRIVATE /W4 /permissive- /EHsc)
target_link_libraries(compat_test PRIVATE version)

# Offline test host (never deployed to DCS).
add_executable(lsodiag_host host/lsodiag_host.cpp)
target_compile_features(lsodiag_host PRIVATE cxx_std_17)
target_compile_definitions(lsodiag_host PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
target_compile_options(lsodiag_host PRIVATE /W4 /permissive- /EHsc)
