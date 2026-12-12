# netplay-kit, pinned (docs/decisions/0002-netplay-kit-pin.md). Only its
# transport is built here, from its sources, as `npk_transport`: the lobby and
# game server come in with milestone 5. Bump the commit and the archive hash
# together, in a PR of their own.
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
