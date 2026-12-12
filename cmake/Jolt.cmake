# Jolt Physics, pinned (docs/decisions/0001-jolt-pin.md). Bump the commit and
# the archive hash together, in a PR of their own.
include(FetchContent)

set(CF_JOLT_COMMIT cf16769bb0ede9c45d57d06068ff0689e9702f5c)  # tag v5.7.0
set(CF_JOLT_SHA256 4a6b3fed152fd0fa3d9a855f0e8ed06e74ecd5fa1021ae2e1fc3249c30d769bd)

# Determinism across Linux (x86_64) and macOS (arm64): same source, same
# defines on every platform, no FMA contraction (Jolt turns it off itself).
set(CROSS_PLATFORM_DETERMINISTIC ON CACHE BOOL "" FORCE)
set(DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
# Only the library: no compute back ends (hair), no debug renderer, no
# profiler, no object stream, no install rules, no Jolt -Werror.
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
set(USE_ASSERTS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
  JoltPhysics
  URL "https://github.com/jrouwe/JoltPhysics/archive/${CF_JOLT_COMMIT}.tar.gz"
  URL_HASH SHA256=${CF_JOLT_SHA256}
  SOURCE_SUBDIR Build
  SYSTEM
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(JoltPhysics)
