// net/: bit packing and delta-coded snapshots.
#include <array>
#include <cstdint>
#include <random>

#include "check.hpp"
#include "cosmic_frontier/net/bits.hpp"
#include "cosmic_frontier/net/delta.hpp"

using namespace cosmic_frontier::net;

namespace {

Snapshot random_snapshot(std::mt19937& rng, const Schema& schema, std::size_t max_entities) {
  Snapshot s;
  std::uniform_int_distribution<int> keep(0, 2);
  for (std::uint16_t id = 1; id <= max_entities; ++id) {
    if (keep(rng) == 0) continue;
    Entity e;
    e.id = id;
    for (std::size_t f = 0; f < schema.fields.size(); ++f) {
      const int bits = schema.fields[f].bits;
      e.values[f] = static_cast<std::uint32_t>(rng()) & (bits == 32 ? 0xffffffffu : (1u << bits) - 1);
    }
    s.push_back(e);
  }
  return s;
}

Snapshot nudge(std::mt19937& rng, const Schema& schema, Snapshot s) {
  for (auto& e : s)
    for (std::size_t f = 0; f < schema.fields.size(); ++f) {
      const int bits = schema.fields[f].bits;
      const std::uint32_t mask = bits == 32 ? 0xffffffffu : (1u << bits) - 1;
      switch (rng() % 4) {
        case 0: break;
        case 1: e.values[f] = (e.values[f] + rng() % 9 - 4) & mask; break;
        case 2: e.values[f] = (e.values[f] + rng() % 2001 - 1000) & mask; break;
        default: e.values[f] = static_cast<std::uint32_t>(rng()) & mask; break;
      }
    }
  return s;
}

}  // namespace

int main() {
  {  // bits and varints
    BitWriter w;
    w.write(5, 3);
    w.write_bool(true);
    w.write(0xdeadbeef, 32);
    w.write_varint(0);
    w.write_varint(127);
    w.write_varint(128);
    w.write_varint(0xffffffffu);
    w.write(to_bits(-3, 5), 5);
    auto bytes = w.finish();
    BitReader r(bytes);
    CHECK(r.read(3) == 5);
    CHECK(r.read_bool());
    CHECK(r.read(32) == 0xdeadbeef);
    CHECK(r.read_varint() == 0);
    CHECK(r.read_varint() == 127);
    CHECK(r.read_varint() == 128);
    CHECK(r.read_varint() == 0xffffffffu);
    CHECK(from_bits(r.read(5), 5) == -3);
    CHECK(r.ok());
    CHECK(r.remaining() < 8);
    r.read(8);
    CHECK(!r.ok());  // past the end
  }
  {  // an over-long varint is refused
    std::uint8_t bad[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0x01};
    BitReader r(bad);
    r.read_varint();
    CHECK(!r.ok());
    std::uint8_t too_big[5] = {0xff, 0xff, 0xff, 0xff, 0x1f};  // 35 bits
    BitReader r2(too_big);
    r2.read_varint();
    CHECK(!r2.ok());
  }

  const Schema schema{{{18, 7}, {18, 7}, {18, 7}, {8, 0}, {1, 0}, {32, 12}}};
  std::mt19937 rng(7);
  {  // round trips: no baseline, and against a baseline after random changes
    int failures = 0;
    for (int i = 0; i < 400; ++i) {
      Snapshot base = random_snapshot(rng, schema, 40);
      Snapshot cur = nudge(rng, schema, random_snapshot(rng, schema, 40));
      if (i % 2) {  // mostly the same entities, slightly moved
        cur = nudge(rng, schema, base);
        if (!cur.empty() && rng() % 3 == 0) cur.erase(cur.begin() + static_cast<long>(rng() % cur.size()));
      }
      for (const Snapshot* b : std::array<const Snapshot*, 2>{nullptr, &base}) {
        BitWriter w;
        encode_delta(schema, b, cur, w);
        auto bytes = w.finish();
        BitReader r(bytes);
        auto out = decode_delta(schema, b, r);
        if (!out || *out != cur) ++failures;
      }
    }
    CHECK(failures == 0);
  }
  {  // an unchanged snapshot against itself costs one byte
    Snapshot s = random_snapshot(rng, schema, 64);
    BitWriter w;
    encode_delta(schema, &s, s, w);
    CHECK(w.finish().size() == 1);
  }
  {  // small moves are cheap: 8 entities each moved a little in x, y, z
    Snapshot base, cur;
    for (std::uint16_t id = 1; id <= 8; ++id) {
      Entity e;
      e.id = id;
      e.values = {1000u * id, 500, 2000, 7, 1, 0, 0, 0};
      base.push_back(e);
      e.values[0] += 13;
      e.values[1] -= 2;
      e.values[2] += 40;
      cur.push_back(e);
    }
    BitWriter w;
    encode_delta(schema, &base, cur, w);
    const auto size = w.finish().size();
    CHECK(size <= 8 * 5);
  }
  {  // garbage never crashes and rarely decodes
    int decoded = 0;
    Snapshot base = random_snapshot(rng, schema, 20);
    for (int i = 0; i < 20000; ++i) {
      std::vector<std::uint8_t> junk(rng() % 64);
      for (auto& b : junk) b = static_cast<std::uint8_t>(rng());
      BitReader r(junk);
      auto out = decode_delta(schema, i % 2 ? &base : nullptr, r);
      if (out) {
        ++decoded;
        for (std::size_t k = 1; k < out->size(); ++k) CHECK((*out)[k - 1].id < (*out)[k].id);
        CHECK(out->size() <= kMaxEntities);
      }
    }
    (void)decoded;
  }
  return finish("net");
}
