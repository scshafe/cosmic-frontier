cmake_minimum_required(VERSION 3.28)
project(cosmic_frontier_core VERSION 0.0.1 LANGUAGES CXX)

# cosmic-frontier: the game's shared C++ core (rules, simulation) used by the macOS client and the Linux server.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

add_library(cosmic_frontier_core src/version.cpp)
add_library(cosmic_frontier::cosmic_frontier_core ALIAS cosmic_frontier_core)
target_include_directories(cosmic_frontier_core PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(cosmic_frontier_core PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(cosmic_frontier_core_smoke_test tests/smoke_test.cpp)
  target_link_libraries(cosmic_frontier_core_smoke_test PRIVATE cosmic_frontier::cosmic_frontier_core)
  add_test(NAME cosmic_frontier_core_smoke COMMAND cosmic_frontier_core_smoke_test)
endif()
