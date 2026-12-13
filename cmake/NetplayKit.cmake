# netplay-kit, pinned (docs/decisions/0002-netplay-kit-pin.md), built here
# from its sources in three parts (its own CMake project is not used: it builds
# its examples and tests):
#   npk_transport  the connection: everything that plays (server, bots, app)
#   npk_client     the session messages (the game server's Join): what a
#                  player's computer needs to join through the lobby
#   npk_json       its JSON: not in the macOS app, whose floor (macOS 14) is
#                  below what netplay-kit's json.cpp needs (std::from_chars
#                  for doubles: macOS 26); see docs/requests/0002
#   npk_hosting    the rest: the game server, the lobby, its home page, HTTP;
#                  for cf_gameserver, npk_lobby, cf_bot and the tests
# Bump the commit and the archive hash together, in a PR of their own.
include(FetchContent)

set(CF_NPK_COMMIT 6fb5f63b664e16bfdc6fb47a0a75fd32fdcc5228)  # main, 2026-12-12 (Merge #31: HostedMatch)
set(CF_NPK_SHA256 19a5485ff87863a435085120912fb61a9729a8be29e601e0d0e1adde1e2efb3f)

FetchContent_Declare(
  netplay_kit
  URL "https://github.com/scshafe/netplay-kit/archive/${CF_NPK_COMMIT}.tar.gz"
  URL_HASH SHA256=${CF_NPK_SHA256}
  SOURCE_SUBDIR "-not-built-here-"  # fetch only; its CMakeLists builds the lobby and more
)
FetchContent_MakeAvailable(netplay_kit)

file(GLOB CF_NPK_TRANSPORT_SOURCES CONFIGURE_DEPENDS ${netplay_kit_SOURCE_DIR}/src/transport/*.cpp)
add_library(npk_transport STATIC ${CF_NPK_TRANSPORT_SOURCES})
target_include_directories(npk_transport SYSTEM PUBLIC ${netplay_kit_SOURCE_DIR}/include)
target_include_directories(npk_transport PRIVATE ${netplay_kit_SOURCE_DIR}/src)
set_target_properties(npk_transport PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

add_library(npk_client STATIC ${netplay_kit_SOURCE_DIR}/src/session/messages.cpp)
target_link_libraries(npk_client PUBLIC npk_transport)
set_target_properties(npk_client PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

if(CF_BUILD_LOBBY)
add_library(npk_json STATIC ${netplay_kit_SOURCE_DIR}/src/json/json.cpp)
target_link_libraries(npk_json PUBLIC npk_transport)
set_target_properties(npk_json PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

file(GLOB CF_NPK_HOSTING_SOURCES CONFIGURE_DEPENDS
     ${netplay_kit_SOURCE_DIR}/src/gameserver/*.cpp ${netplay_kit_SOURCE_DIR}/src/http/*.cpp
     ${netplay_kit_SOURCE_DIR}/src/lobby/*.cpp ${netplay_kit_SOURCE_DIR}/src/util/*.cpp
     ${netplay_kit_SOURCE_DIR}/src/session/*.cpp ${netplay_kit_SOURCE_DIR}/src/version.cpp)
list(REMOVE_ITEM CF_NPK_HOSTING_SOURCES ${netplay_kit_SOURCE_DIR}/src/session/messages.cpp)
find_package(Threads REQUIRED)  # its http::Lookup resolves names on a helper thread
add_library(npk_hosting STATIC ${CF_NPK_HOSTING_SOURCES})
target_link_libraries(npk_hosting PUBLIC npk_client npk_json Threads::Threads)
target_include_directories(npk_hosting PRIVATE ${netplay_kit_SOURCE_DIR}/src)
set_target_properties(npk_hosting PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

# netplay-kit's lobby, as netplay-kit builds it (the stack's image runs it).
add_executable(npk_lobby ${netplay_kit_SOURCE_DIR}/apps/npk_lobby.cpp)
target_link_libraries(npk_lobby PRIVATE npk_hosting)
set_target_properties(npk_lobby PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
endif()
