#pragma once

// Entity snapshots and their delta encoding (docs/design.md, "Network
// protocol" and point 3). Part of net/: knows nothing of this game.
//
// A snapshot is a list of entities sorted by id; each entity is a fixed list
// of unsigned fields described by a Schema (width in bits, and optionally a
// smaller width for small changes). A snapshot is encoded against a baseline
// the receiver already has (or none):
//   - an entity equal to its baseline is not written at all;
//   - a changed entity writes, per field, whether it changed and then either a
//     small difference or the full value;
//   - an entity new to the baseline writes every field in full;
//   - an entity in the baseline but not in the snapshot is written as removed.
// Each snapshot is made for one receiver, so "send only what is near" later
// changes which entities are listed and nothing in the format.

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "cosmic_frontier/net/bits.hpp"

namespace cosmic_frontier::net {

inline constexpr std::size_t kMaxFields = 8;
inline constexpr std::size_t kMaxEntities = 1024;

struct Field {
  std::uint8_t bits = 32;       // 1..32
  std::uint8_t small_bits = 0;  // 0: no small form; else 2..bits-1, a signed difference
};

struct Schema {
  std::vector<Field> fields;  // at most kMaxFields
};

struct Entity {
  std::uint16_t id = 0;
  std::array<std::uint32_t, kMaxFields> values{};
  friend bool operator==(const Entity&, const Entity&) = default;
};

using Snapshot = std::vector<Entity>;  // sorted by id, ids unique

// Values wider than their field are masked. baseline may be null.
void encode_delta(const Schema& schema, const Snapshot* baseline, const Snapshot& current, BitWriter& out);

// The snapshot, or nothing if the input is malformed (ids out of order, too
// many entities, removing an entity the baseline does not have, truncated).
std::optional<Snapshot> decode_delta(const Schema& schema, const Snapshot* baseline, BitReader& in);

}  // namespace cosmic_frontier::net
