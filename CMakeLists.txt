cmake_minimum_required(VERSION 3.24)
project(snes2DHD C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

set(ARES_DIR ${CMAKE_SOURCE_DIR}/external/ares)

# ares generates this header with sourcery. The headless runner only needs the
# optional controller crosshairs, so empty images stand in for the PNGs.
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/generated/ares/resource)
file(WRITE ${CMAKE_BINARY_DIR}/generated/ares/resource/resource.hpp
"#pragma once\n"
"namespace Resource::Sprite::SuperFamicom {\n"
"  inline nall::image CrosshairBlue;\n"
"  inline nall::image CrosshairGreen;\n"
"  inline nall::image CrosshairRed;\n"
"}\n"
)

add_library(snes2dhd_core STATIC
  ${ARES_DIR}/ares/ares/memory/fixed-allocator.cpp
  ${ARES_DIR}/ares/sfc/sfc.cpp
  ${ARES_DIR}/ares/component/processor/arm7tdmi/arm7tdmi.cpp
  ${ARES_DIR}/ares/component/processor/gsu/gsu.cpp
  ${ARES_DIR}/ares/component/processor/hg51b/hg51b.cpp
  ${ARES_DIR}/ares/component/processor/spc700/spc700.cpp
  ${ARES_DIR}/ares/component/processor/upd96050/upd96050.cpp
  ${ARES_DIR}/ares/component/processor/wdc65816/wdc65816.cpp
  ${ARES_DIR}/nall/nall/nall.cpp
  ${ARES_DIR}/nall/nall/sljitAllocator.cpp
  ${ARES_DIR}/libco/libco.c
  ${ARES_DIR}/thirdparty/sljit/sljit_src/sljitLir.c
  src/core/core.cpp
  src/core/tap_adapter.cpp
)

target_include_directories(snes2dhd_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_include_directories(snes2dhd_core SYSTEM PUBLIC
  ${CMAKE_BINARY_DIR}/generated
  ${ARES_DIR}
  ${ARES_DIR}/ares
  ${ARES_DIR}/nall
  ${ARES_DIR}/thirdparty
)

target_compile_definitions(snes2dhd_core PUBLIC
  CORE_SFC
  PROFILE_PERFORMANCE
  SLJIT_HAVE_CONFIG_PRE=1
  SLJIT_HAVE_CONFIG_POST=1
  $<$<CONFIG:Debug>:BUILD_DEBUG>
  $<$<NOT:$<CONFIG:Debug>>:BUILD_RELEASE>
)

find_package(Threads REQUIRED)
target_link_libraries(snes2dhd_core PUBLIC Threads::Threads ${CMAKE_DL_LIBS})

add_executable(snes2dhd-headless src/headless/main.cpp)
target_link_libraries(snes2dhd-headless PRIVATE snes2dhd_tools)

add_executable(test_reload tests/headless/test_reload.cpp)
target_link_libraries(test_reload PRIVATE snes2dhd_core)

add_executable(test_input tests/headless/test_input.cpp)
target_link_libraries(test_input PRIVATE snes2dhd_core)

add_executable(test_cartridge tests/headless/test_cartridge.cpp)
target_link_libraries(test_cartridge PRIVATE snes2dhd_core)

add_executable(test_save_state tests/headless/test_save_state.cpp)
target_link_libraries(test_save_state PRIVATE snes2dhd_core)

add_executable(test_frame_state tests/headless/test_frame_state.cpp)
target_link_libraries(test_frame_state PRIVATE snes2dhd_core)

add_library(snes2dhd_profile STATIC
  src/profile/profile.cpp
)
target_include_directories(snes2dhd_profile PUBLIC ${CMAKE_SOURCE_DIR}/src)

add_executable(test_profile tests/profile/test_profile.cpp)
target_link_libraries(test_profile PRIVATE snes2dhd_profile)

add_library(snes2dhd_tools STATIC
  src/tools/tile_hash.cpp
)
target_include_directories(snes2dhd_tools PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(snes2dhd_tools PUBLIC snes2dhd_core)

add_executable(test_tile_hash tests/tools/test_tile_hash.cpp)
target_link_libraries(test_tile_hash PRIVATE snes2dhd_tools)

add_library(snes2dhd_scene STATIC
  src/scene/scene_builder.cpp
)
target_include_directories(snes2dhd_scene PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(snes2dhd_scene PUBLIC snes2dhd_profile snes2dhd_tools)

add_executable(test_scene_builder tests/scene/test_scene_builder.cpp)
target_link_libraries(test_scene_builder PRIVATE snes2dhd_scene snes2dhd_tools)

find_package(SDL3 REQUIRED CONFIG COMPONENTS SDL3)
add_executable(snes2dhd src/frontend/main.cpp src/frontend/hd_preview.cpp)
target_link_libraries(snes2dhd PRIVATE snes2dhd_core snes2dhd_renderer SDL3::SDL3)

add_library(launcher_pad SHARED src/frontend/launcher_pad.cpp)
target_include_directories(launcher_pad PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(launcher_pad PRIVATE SDL3::SDL3)
add_dependencies(snes2dhd launcher_pad)

add_executable(snes2dhd-gpu-snap src/tools/gpu_snap.cpp src/frontend/hd_preview.cpp)
target_link_libraries(snes2dhd-gpu-snap PRIVATE snes2dhd_core snes2dhd_renderer SDL3::SDL3)

add_executable(test_keyboard_input tests/frontend/test_keyboard_input.cpp)
target_include_directories(test_keyboard_input PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(test_keyboard_input PRIVATE SDL3::SDL3)

add_executable(test_gamepad_input tests/frontend/test_gamepad_input.cpp)
target_include_directories(test_gamepad_input PRIVATE ${CMAKE_SOURCE_DIR}/src)

add_executable(test_frame_pacer tests/frontend/test_frame_pacer.cpp)
target_include_directories(test_frame_pacer PRIVATE ${CMAKE_SOURCE_DIR}/src)

add_executable(test_render_toggle tests/frontend/test_render_toggle.cpp)
target_link_libraries(test_render_toggle PRIVATE snes2dhd_scene)

add_executable(test_hd_frame tests/frontend/test_hd_frame.cpp)
target_link_libraries(test_hd_frame PRIVATE snes2dhd_core)

add_executable(test_hd_preview tests/frontend/test_hd_preview.cpp src/frontend/hd_preview.cpp)
target_link_libraries(test_hd_preview PRIVATE snes2dhd_renderer)

add_library(snes2dhd_renderer STATIC
  src/renderer/gpu_presenter.cpp
  src/renderer/renderer.cpp
  src/renderer/post_fx.cpp
  src/renderer/voxel_mesh.cpp
)
target_include_directories(snes2dhd_renderer PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(snes2dhd_renderer PUBLIC snes2dhd_scene PRIVATE SDL3::SDL3)

add_executable(test_renderer tests/renderer/test_renderer.cpp)
target_link_libraries(test_renderer PRIVATE snes2dhd_renderer)

add_executable(test_post_fx tests/renderer/test_post_fx.cpp)
target_link_libraries(test_post_fx PRIVATE snes2dhd_renderer)

add_executable(test_voxel_mesh tests/renderer/test_voxel_mesh.cpp)
target_link_libraries(test_voxel_mesh PRIVATE snes2dhd_renderer)

find_package(X11 QUIET)
if(X11_FOUND)
  add_executable(test_gpu_shadow_receivers tests/frontend/test_gpu_shadow_receivers.cpp src/frontend/hd_preview.cpp)
  target_link_libraries(test_gpu_shadow_receivers PRIVATE snes2dhd_renderer SDL3::SDL3 X11::X11)
endif()

enable_testing()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME headless_min_rom
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/headless/test_headless.py
          $<TARGET_FILE:snes2dhd-headless> $<TARGET_FILE:test_cartridge>
)
add_test(NAME headless_reload
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/headless/test_reload.py $<TARGET_FILE:test_reload>
)
add_test(NAME headless_input
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/headless/test_input.py $<TARGET_FILE:test_input>
)
add_test(NAME cartridge_mapping
  COMMAND $<TARGET_FILE:test_cartridge>
)
add_test(NAME headless_save_state
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/headless/test_save_state.py $<TARGET_FILE:test_save_state>
)
add_test(NAME frame_state
  COMMAND $<TARGET_FILE:test_frame_state>
)
add_test(NAME keyboard_input
  COMMAND $<TARGET_FILE:test_keyboard_input>
)
add_test(NAME gamepad_input
  COMMAND $<TARGET_FILE:test_gamepad_input>
)
add_test(NAME frame_pacer
  COMMAND $<TARGET_FILE:test_frame_pacer>
)
add_test(NAME render_toggle
  COMMAND $<TARGET_FILE:test_render_toggle>
)
add_test(NAME make_m2_demo
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/frontend/make_m2_demo_rom.py
          ${CMAKE_BINARY_DIR}/m2-demo.sfc ${CMAKE_BINARY_DIR}/m2-demo.json
)
set_tests_properties(make_m2_demo PROPERTIES FIXTURES_SETUP m2_demo)
add_test(NAME make_m2_mode7_demo
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/frontend/make_m2_demo_rom.py --mode7
          ${CMAKE_BINARY_DIR}/m2-mode7.sfc ${CMAKE_BINARY_DIR}/m2-mode7.json
)
set_tests_properties(make_m2_mode7_demo PROPERTIES FIXTURES_SETUP m2_mode7)
add_test(NAME make_m2_mode7_motion
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/frontend/make_m2_demo_rom.py --mode7-motion
          ${CMAKE_BINARY_DIR}/m2-mode7-motion.sfc ${CMAKE_BINARY_DIR}/m2-mode7-motion.json
)
set_tests_properties(make_m2_mode7_motion PROPERTIES FIXTURES_SETUP m2_mode7_motion)
set(mode7_raster_roms)
set(mode7_raster_fixtures)
foreach(parameter unchanged a b c d hoffset voffset hcenter vcenter)
  add_test(NAME make_m2_mode7_raster_${parameter}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/frontend/make_m2_demo_rom.py --mode7-raster ${parameter}
            ${CMAKE_BINARY_DIR}/m2-mode7-raster-${parameter}.sfc ${CMAKE_BINARY_DIR}/m2-mode7-raster-${parameter}.json
  )
  set_tests_properties(make_m2_mode7_raster_${parameter} PROPERTIES FIXTURES_SETUP m2_mode7_raster_${parameter})
  list(APPEND mode7_raster_roms ${CMAKE_BINARY_DIR}/m2-mode7-raster-${parameter}.sfc)
  list(APPEND mode7_raster_fixtures m2_mode7_raster_${parameter})
endforeach()
foreach(split horizon exit)
  add_test(NAME make_m2_mode7_split_${split}
    COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/frontend/make_m2_demo_rom.py --mode7-split ${split}
            ${CMAKE_BINARY_DIR}/m2-mode7-split-${split}.sfc ${CMAKE_BINARY_DIR}/m2-mode7-split-${split}.json
  )
  set_tests_properties(make_m2_mode7_split_${split} PROPERTIES FIXTURES_SETUP m2_mode7_split_${split})
endforeach()
add_test(NAME hd_frame
  COMMAND $<TARGET_FILE:test_hd_frame> ${CMAKE_BINARY_DIR}/m2-demo.sfc ${CMAKE_BINARY_DIR}/m2-mode7.sfc
          ${CMAKE_BINARY_DIR}/m2-mode7-motion.sfc ${mode7_raster_roms}
          ${CMAKE_BINARY_DIR}/m2-mode7-split-horizon.sfc ${CMAKE_BINARY_DIR}/m2-mode7-split-exit.sfc
)
set_tests_properties(hd_frame PROPERTIES FIXTURES_REQUIRED "m2_demo;m2_mode7;m2_mode7_motion;${mode7_raster_fixtures};m2_mode7_split_horizon;m2_mode7_split_exit")
add_test(NAME hd_preview
  COMMAND $<TARGET_FILE:test_hd_preview>
)
if(X11_FOUND)
  find_program(XVFB_RUN xvfb-run)
  find_program(XVFB_SERVER Xvfb)
  find_program(XAUTH xauth)
  if(XVFB_RUN AND XVFB_SERVER AND XAUTH)
    add_test(NAME gpu_shadow_receivers
      COMMAND ${XVFB_RUN} -a ${CMAKE_COMMAND} -E env SDL_VIDEO_DRIVER=x11 SDL_AUDIO_DRIVER=dummy
              $<TARGET_FILE:test_gpu_shadow_receivers>
    )
  else()
    add_test(NAME gpu_shadow_receivers
      COMMAND ${CMAKE_COMMAND} -E env SDL_VIDEO_DRIVER=x11 SDL_AUDIO_DRIVER=dummy
              $<TARGET_FILE:test_gpu_shadow_receivers>
    )
  endif()
  set_tests_properties(gpu_shadow_receivers PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
else()
  add_test(NAME gpu_shadow_receivers COMMAND ${CMAKE_COMMAND} -E echo "SKIP missing X11 development files")
  set_tests_properties(gpu_shadow_receivers PROPERTIES SKIP_REGULAR_EXPRESSION "SKIP missing X11")
endif()
add_test(NAME profile_loader
  COMMAND $<TARGET_FILE:test_profile>
)
add_test(NAME profile_schema
  COMMAND Python3::Interpreter -I ${CMAKE_SOURCE_DIR}/tests/profile/test_profile_schema.py
          ${CMAKE_BINARY_DIR}/m2-demo.json ${CMAKE_BINARY_DIR}/m2-mode7.json
)
set_tests_properties(profile_schema PROPERTIES FIXTURES_REQUIRED "m2_demo;m2_mode7" SKIP_RETURN_CODE 77)
add_test(NAME scene_builder
  COMMAND $<TARGET_FILE:test_scene_builder>
)
add_test(NAME renderer_geometry
  COMMAND $<TARGET_FILE:test_renderer>
)
add_test(NAME post_fx
  COMMAND $<TARGET_FILE:test_post_fx>
)
add_test(NAME voxel_mesh
  COMMAND $<TARGET_FILE:test_voxel_mesh>
)
add_test(NAME tile_hash
  COMMAND $<TARGET_FILE:test_tile_hash>
)
add_test(NAME make_min_rom
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/headless/make_min_rom.py ${CMAKE_BINARY_DIR}/min.sfc
)
set_tests_properties(make_min_rom PROPERTIES FIXTURES_SETUP min_rom)
add_test(NAME frontend_smoke
  COMMAND ${CMAKE_COMMAND} -E env SDL_VIDEO_DRIVER=offscreen $<TARGET_FILE:snes2dhd> --quit-after 120 ${CMAKE_BINARY_DIR}/min.sfc
)
set_tests_properties(frontend_smoke PROPERTIES FIXTURES_REQUIRED min_rom TIMEOUT 120)
add_test(NAME frontend_profile_mismatch
  COMMAND ${CMAKE_COMMAND} -E env SDL_VIDEO_DRIVER=offscreen SDL_AUDIO_DRIVER=dummy
          $<TARGET_FILE:snes2dhd> --quit-after 3 --profile ${CMAKE_BINARY_DIR}/m2-demo.json
          ${CMAKE_BINARY_DIR}/min.sfc
)
set_tests_properties(frontend_profile_mismatch PROPERTIES FIXTURES_REQUIRED "min_rom;m2_demo" TIMEOUT 30)
add_test(NAME frame_hashes COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tests/roms/check_frame_hashes.py --headless $<TARGET_FILE:snes2dhd-headless> --roms ${CMAKE_BINARY_DIR}/test-roms --golden ${CMAKE_SOURCE_DIR}/tests/golden/frame-hashes.txt)
