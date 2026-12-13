cmake_minimum_required(VERSION 3.28)
# The oldest macOS the app runs on; set before project() so every target uses it.
set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Oldest macOS the app supports")
project(cosmic_frontier_core VERSION 0.0.1 LANGUAGES CXX)

# cosmic-frontier: the game's shared C++ core (rules, simulation) used by the macOS client and the Linux server.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(cmake/Jolt.cmake)
# The lobby's parts: the lobby client (the app, cf_bot --lobby), cf_gameserver, npk_lobby. Off only
# for a build without netplay-kit's JSON and hosting; the macOS app needs them.
option(CF_BUILD_LOBBY "Build the lobby's parts (the app's lobby, cf_gameserver, npk_lobby, cf_bot --lobby)" ON)
include(cmake/NetplayKit.cmake)

# The simulation follows Jolt's rules for cross-platform determinism
# (docs/design.md, "Physics"): precise floating point, no contraction.
set(CF_FP_FLAGS -ffp-contract=off)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  list(APPEND CF_FP_FLAGS -ffp-model=precise)
endif()

add_library(cosmic_frontier_core
  src/version.cpp
  src/input.cpp
  src/level.cpp
  src/world.cpp
  src/bot.cpp
  src/net/bits.cpp
  src/net/delta.cpp
  src/protocol.cpp
  src/server_match.cpp
  src/client_match.cpp
  src/combat.cpp)
add_library(cosmic_frontier::cosmic_frontier_core ALIAS cosmic_frontier_core)
target_include_directories(cosmic_frontier_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_link_libraries(cosmic_frontier_core PUBLIC Jolt)
target_compile_options(cosmic_frontier_core PRIVATE ${CF_FP_FLAGS})
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(cosmic_frontier_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# The matches on netplay-kit's transport (server, bots, load test).
add_library(cosmic_frontier_host src/host.cpp)
target_link_libraries(cosmic_frontier_host PUBLIC cosmic_frontier_core npk_client)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(cosmic_frontier_host PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# The lobby's parts: a player's side of it (lobby_client, lobby_view: the app and cf_bot), and our
# match behind netplay-kit's game server.
if(CF_BUILD_LOBBY)
add_library(cosmic_frontier_lobby src/lobby_client.cpp src/lobby_view.cpp)
target_link_libraries(cosmic_frontier_lobby PUBLIC cosmic_frontier_host npk_json)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(cosmic_frontier_lobby PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# A match through netplay-kit's lobby: our match behind its game server.
add_library(cosmic_frontier_hosted src/hosted.cpp)
target_link_libraries(cosmic_frontier_hosted PUBLIC cosmic_frontier_lobby npk_hosting)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(cosmic_frontier_hosted PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_executable(cf_gameserver server/gameserver_main.cpp)
target_link_libraries(cf_gameserver PRIVATE cosmic_frontier_hosted)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(cf_gameserver PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
endif()

# The client without a window: what the macOS app draws and how input becomes
# aim and movement (docs/design.md, point 4). Built and tested everywhere.
add_library(cosmic_frontier_client src/client/math.cpp src/client/sounds.cpp src/client/game_client.cpp)
target_link_libraries(cosmic_frontier_client PUBLIC cosmic_frontier_host)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(cosmic_frontier_client PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

# The executables: the game server and the headless bots.
foreach(exe cf_server cf_bot)
  if(exe STREQUAL "cf_server")
    add_executable(${exe} server/main.cpp server/health.cpp)
  else()
    add_executable(${exe} tools/cf_bot.cpp)
  endif()
  if(CF_BUILD_LOBBY)
    target_link_libraries(${exe} PRIVATE cosmic_frontier_lobby npk_hosting)
    target_compile_definitions(${exe} PRIVATE CF_WITH_LOBBY=1)
  else()
    target_link_libraries(${exe} PRIVATE cosmic_frontier_host)
  endif()
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(${exe} PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
endforeach()

# The macOS app: AppKit, Metal and the shared client. Built only on macOS
# (CI's macos job and the owner's Mac).
if(APPLE)
  enable_language(OBJCXX)
  add_executable(CosmicFrontier MACOSX_BUNDLE app/macos/main.mm app/macos/lobby_window.mm app/macos/metal_renderer.mm
    app/macos/audio.mm
    levels/box.level)
  set_source_files_properties(levels/box.level PROPERTIES MACOSX_PACKAGE_LOCATION Resources/levels)
  set_target_properties(CosmicFrontier PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "Cosmic Frontier"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.scshafe.cosmic-frontier"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")
  if(NOT CF_BUILD_LOBBY)
    message(FATAL_ERROR "The macOS app needs CF_BUILD_LOBBY (its lobby screens)")
  endif()
  target_link_libraries(CosmicFrontier PRIVATE cosmic_frontier_client cosmic_frontier_lobby
    "-framework AppKit" "-framework Metal" "-framework MetalKit" "-framework QuartzCore" "-framework CoreGraphics"
    "-framework ImageIO" "-framework UniformTypeIdentifiers" "-framework AVFoundation")
  target_compile_options(CosmicFrontier PRIVATE -fobjc-arc -Wall -Wextra -Wno-unused-parameter -Werror)
endif()

include(CTest)
if(BUILD_TESTING)
  set(CF_LEVELS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/levels")
  set(CF_GOLDEN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests/golden")
  foreach(name smoke input level movement determinism bot net protocol netcode combat match)
    add_executable(cf_${name}_test tests/${name}_test.cpp)
    target_link_libraries(cf_${name}_test PRIVATE cosmic_frontier::cosmic_frontier_core)
    target_compile_options(cf_${name}_test PRIVATE ${CF_FP_FLAGS})
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
      target_compile_options(cf_${name}_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
    target_compile_definitions(cf_${name}_test PRIVATE
      CF_LEVELS_DIR="${CF_LEVELS_DIR}" CF_GOLDEN_DIR="${CF_GOLDEN_DIR}")
    add_test(NAME cf_${name} COMMAND cf_${name}_test)
  endforeach()

  if(CF_BUILD_LOBBY)
  add_executable(cf_lobby_view_test tests/lobby_view_test.cpp)
  target_link_libraries(cf_lobby_view_test PRIVATE cosmic_frontier_lobby)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(cf_lobby_view_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME cf_lobby_view COMMAND cf_lobby_view_test)
  add_executable(cf_lobby_test tests/lobby_test.cpp)
  target_link_libraries(cf_lobby_test PRIVATE cosmic_frontier_hosted cosmic_frontier_client)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(cf_lobby_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  target_compile_definitions(cf_lobby_test PRIVATE CF_LEVELS_DIR="${CF_LEVELS_DIR}")
  add_test(NAME cf_lobby COMMAND cf_lobby_test)
  endif()
  add_executable(cf_client_test tests/client_test.cpp)
  target_link_libraries(cf_client_test PRIVATE cosmic_frontier_client)
  target_compile_definitions(cf_client_test PRIVATE CF_LEVELS_DIR="${CF_LEVELS_DIR}")
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(cf_client_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME cf_client COMMAND cf_client_test)

  add_executable(cf_loadtest tests/loadtest.cpp)
  if(CF_BUILD_LOBBY)
    target_link_libraries(cf_loadtest PRIVATE cosmic_frontier_hosted)
    target_compile_definitions(cf_loadtest PRIVATE CF_WITH_LOBBY=1)
  else()
    target_link_libraries(cf_loadtest PRIVATE cosmic_frontier_host)
  endif()
  target_compile_definitions(cf_loadtest PRIVATE CF_LEVELS_DIR="${CF_LEVELS_DIR}")
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(cf_loadtest PRIVATE -Wall -Wextra -Wpedantic -Werror)
  endif()
  add_test(NAME cf_loadtest_8 COMMAND cf_loadtest --players 8 --seconds 20 --check)
  add_test(NAME cf_loadtest_64 COMMAND cf_loadtest --players 64 --seconds 10 --check)
  add_test(NAME cf_loadtest_64_worst COMMAND cf_loadtest --players 64 --seconds 10 --check --no-damage)

  # The real executables over UDP on loopback.
  add_test(NAME cf_e2e COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/scripts/e2e $<TARGET_FILE:cf_server> $<TARGET_FILE:cf_bot>)
  if(CF_BUILD_LOBBY)
    add_test(NAME cf_lobby_e2e COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/scripts/lobby-e2e
             $<TARGET_FILE:npk_lobby> $<TARGET_FILE:cf_gameserver> $<TARGET_FILE:cf_bot>)
  endif()
  set_tests_properties(cf_e2e PROPERTIES TIMEOUT 60)

  if(APPLE)
    # One frame of the level rendered off screen and read back (skipped when
    # the machine has no Metal device).
    add_test(NAME cf_app_check COMMAND $<TARGET_FILE:CosmicFrontier> --check)
  endif()

  # Not a test: prints server time per step for 8 and 64 bots (docs/design.md, budgets).
  add_executable(cf_step_bench tests/step_bench.cpp)
  target_link_libraries(cf_step_bench PRIVATE cosmic_frontier::cosmic_frontier_core)
  target_compile_options(cf_step_bench PRIVATE ${CF_FP_FLAGS})
  target_compile_definitions(cf_step_bench PRIVATE CF_LEVELS_DIR="${CF_LEVELS_DIR}")
endif()
