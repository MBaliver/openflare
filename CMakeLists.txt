cmake_minimum_required(VERSION 3.20)
project(openflare C)
if(WIN32)
  enable_language(RC)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  add_compile_options(-Wall -Wextra -Wno-unused-parameter)
endif()

# Portable engine core: plain C, stdio only, no platform headers.
add_library(sfcore STATIC
  src/core/fs.c
  src/core/lz.c
  src/core/upd.c
  src/core/blit.c
  src/core/caf.c
  src/core/gnd.c
  src/core/obl.c
  src/core/geom.c
  src/core/nav.c
  src/core/walk.c
  src/core/voc.c
  src/core/aid.c
  src/core/mct.c
  src/core/ibn.c
  src/core/tbd.c
  src/core/sbox.c
  src/core/scs.c
  src/core/scr.c
  src/core/crt_rand.c
  src/core/combat.c
  src/core/missile.c
  src/core/mine.c
  src/core/spell.c
  src/core/partner.c
  src/core/partner_ai.c
  src/core/card.c
  src/core/sfcfg.c
  src/core/msk.c
  src/core/econ.c
  src/core/loot.c
  src/core/pstat.c
  src/core/ssv.c
  src/core/ssv_write.c
  src/core/osx.c
  src/core/newchar.c
  src/core/cam.c
  src/core/i18n.c
  src/core/ui_layout.c
  src/core/cfg.c
  src/core/map.c
  src/core/sfx.c
  src/core/netpkt.c
  src/core/netlink.c
  src/core/netsess.c
)
target_include_directories(sfcore PUBLIC src/core)
if(UNIX)
  target_link_libraries(sfcore PUBLIC m)
endif()

if(NINTENDO_3DS)
  # devkitPro: cmake -B build3ds -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/3DS.cmake
  find_program(PICASSO picasso HINTS ${DEVKITPRO}/tools/bin $ENV{DEVKITPRO}/tools/bin REQUIRED)
  find_program(BIN2S bin2s HINTS ${DEVKITPRO}/tools/bin $ENV{DEVKITPRO}/tools/bin REQUIRED)
  enable_language(ASM)
  set(G ${CMAKE_CURRENT_BINARY_DIR}/shader)
  file(MAKE_DIRECTORY ${G})
  add_custom_command(OUTPUT ${G}/gpu_shbin.s ${G}/gpu_shbin.h
    COMMAND ${PICASSO} -o ${G}/gpu.shbin ${CMAKE_CURRENT_SOURCE_DIR}/src/platform/3ds/gpu.v.pica
    COMMAND ${BIN2S} -H ${G}/gpu_shbin.h ${G}/gpu.shbin > ${G}/gpu_shbin.s
    DEPENDS src/platform/3ds/gpu.v.pica VERBATIM)
  add_executable(sf3ds src/platform/3ds/main.c src/platform/3ds/gpu.c ${G}/gpu_shbin.s ${G}/gpu_shbin.h)
  target_include_directories(sf3ds PRIVATE ${G})
  target_link_libraries(sf3ds sfcore citro3d ctru m)
  # The game itself: the PC's front-end on a small stand-in for SDL (sdl3ds.c). SDL3_INCLUDE = the folder with SDL3/SDL.h.
  find_path(SDL3_INCLUDE SDL3/SDL.h PATHS /usr/include /usr/local/include NO_CMAKE_FIND_ROOT_PATH)
  if(SDL3_INCLUDE)
    file(MAKE_DIRECTORY ${G}/sdl)
    file(CREATE_LINK ${SDL3_INCLUDE}/SDL3 ${G}/sdl/SDL3 SYMBOLIC) # not all of /usr/include
    set(P src/platform/sdl3)
    add_executable(openflare ${P}/sfplay.c ${P}/play_audio.c ${P}/play_world.c ${P}/play_game.c ${P}/play_ui.c ${P}/play_keys.c
      ${P}/play_pet.c ${P}/play_par.c ${P}/play_region.c ${P}/play_stack.c ${P}/play_input.c ${P}/play_title.c ${P}/play_select.c
      ${P}/play_mode.c ${P}/play_endgame.c ${P}/play_replay.c ${P}/play_scrtest.c ${P}/play_actor.c ${P}/play_net.c
      ${P}/play_netpage.c ${P}/play_gamedir.c
      src/platform/3ds/sdl3ds.c src/platform/3ds/net_none.c src/platform/3ds/gpu.c ${G}/gpu_shbin.s ${G}/gpu_shbin.h)
    target_include_directories(openflare PRIVATE ${G} ${G}/sdl ${P} src/platform/3ds)
    target_link_libraries(openflare sfcore citro3d ctru m)
    target_compile_options(openflare PRIVATE -Wno-format) # int32_t is long here, as wide as the int of %d
    ctr_generate_smdh(openflare.smdh NAME "OpenFlare" DESCRIPTION "ShadowFlare" AUTHOR "MBaliver")
    ctr_create_3dsx(openflare SMDH openflare.smdh)
  endif()
  ctr_generate_smdh(sf3ds.smdh NAME "OpenFlare" DESCRIPTION "ShadowFlare map viewer" AUTHOR "OpenFlare")
  ctr_create_3dsx(sf3ds SMDH sf3ds.smdh)
  return()
endif()

enable_testing()
add_executable(net_test tests/net_test.c)
target_link_libraries(net_test sfcore)
add_test(NAME net_test COMMAND net_test)
add_executable(osx_test tests/osx_test.c)
target_link_libraries(osx_test sfcore)
add_test(NAME osx_test COMMAND osx_test WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
add_executable(nav_test tests/nav_test.c)
target_link_libraries(nav_test sfcore)
add_test(NAME nav_test COMMAND nav_test)

add_executable(sfinfo tools/sfinfo.c)
target_link_libraries(sfinfo sfcore)
add_executable(sfsetscen tools/sfsetscen.c)
target_link_libraries(sfsetscen sfcore)

find_package(SDL3 CONFIG)
if(SDL3_FOUND)
  add_executable(sfview src/platform/sdl3/sfview.c)
  target_link_libraries(sfview sfcore SDL3::SDL3)
  add_executable(sfmap src/platform/sdl3/sfmap.c)
  target_link_libraries(sfmap sfcore SDL3::SDL3)
  add_executable(sfanim src/platform/sdl3/sfanim.c)
  target_link_libraries(sfanim sfcore SDL3::SDL3)
  add_executable(net_io_test tests/net_io_test.c src/platform/sdl3/net_io.c)
  target_include_directories(net_io_test PRIVATE src/platform/sdl3)
  target_link_libraries(net_io_test sfcore SDL3::SDL3)
  add_test(NAME net_io_test COMMAND net_io_test 12731)
  add_executable(sfplay
    src/platform/sdl3/sfplay.c
    src/platform/sdl3/play_audio.c
    src/platform/sdl3/play_world.c
    src/platform/sdl3/play_game.c
    src/platform/sdl3/play_ui.c
    src/platform/sdl3/play_keys.c
    src/platform/sdl3/play_pet.c
    src/platform/sdl3/play_par.c
    src/platform/sdl3/play_region.c src/platform/sdl3/play_stack.c
    src/platform/sdl3/play_input.c
    src/platform/sdl3/play_title.c
    src/platform/sdl3/play_select.c
    src/platform/sdl3/play_mode.c
    src/platform/sdl3/play_endgame.c
    src/platform/sdl3/play_scrtest.c
    src/platform/sdl3/play_replay.c
    src/platform/sdl3/net_io.c
    src/platform/sdl3/play_actor.c
    src/platform/sdl3/play_net.c
    src/platform/sdl3/play_netpage.c
    src/platform/sdl3/play_gamedir.c
  )
  target_link_libraries(sfplay sfcore SDL3::SDL3 $<$<PLATFORM_ID:Linux>:m>)
  if(WIN32)
    target_sources(sfplay PRIVATE src/platform/sdl3/sfplay.rc)
    # the version in the program's properties: the release's tag, or the last one and the commits since
    execute_process(COMMAND git -c safe.directory=* describe --tags WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                    OUTPUT_VARIABLE OF_VERSION OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    if(NOT OF_VERSION MATCHES "^v([0-9]+)\\.([0-9]+)\\.([0-9]+)")
      set(OF_VERSION "v0.0.0")
      string(REGEX MATCH "^v([0-9]+)\\.([0-9]+)\\.([0-9]+)" _ "${OF_VERSION}")
    endif()
    set(OF_VERSION_NUM "${CMAKE_MATCH_1},${CMAKE_MATCH_2},${CMAKE_MATCH_3},0")
    configure_file(src/platform/sdl3/version.h.in ${CMAKE_BINARY_DIR}/gen/of_version.h)
    target_include_directories(sfplay PRIVATE ${CMAKE_BINARY_DIR}/gen)
    set_target_properties(sfplay PROPERTIES WIN32_EXECUTABLE ON) # no console behind the game
    target_link_libraries(sfplay ws2_32)
    target_link_libraries(net_io_test ws2_32)
  endif()
  # writes openflare-extras.cfg in its own folder of the build tree, never the user's
  file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/extras_test)
  add_test(NAME extras_test COMMAND sfplay --test-extras WORKING_DIRECTORY ${CMAKE_BINARY_DIR}/extras_test)
endif()
