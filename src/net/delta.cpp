#include "cosmic_frontier/net/delta.hpp"

#include <algorithm>

namespace cosmic_frontier::net {
namespace {

std::uint32_t mask(int bits) { return bits >= 32 ? 0xffffffffu : (1u << bits) - 1; }

const Entity* find(const Snapshot* s, std::uint16_t id) {
  if (!s) return nullptr;
  auto it = std::lower_bound(s->begin(), s->end(), id, [](const Entity& e, std::uint16_t v) { return e.id < v; });
  return it != s->end() && it->id == id ? &*it : nullptr;
}

void write_field(const Field& f, std::uint32_t base, std::uint32_t value, BitWriter& out) {
  if (f.small_bits) {
    const std::int32_t diff = from_bits((value - base) & mask(f.bits), f.bits);
    const std::int32_t lim = 1 << (f.small_bits - 1);
    if (diff >= -lim && diff < lim) {
      out.write_bool(true);
      out.write(to_bits(diff, f.small_bits), f.small_bits);
      return;
    }
    out.write_bool(false);
  }
  out.write(value, f.bits);
}

std::uint32_t read_field(const Field& f, std::uint32_t base, BitReader& in) {
  if (f.small_bits && in.read_bool()) {
    const std::int32_t diff = from_bits(in.read(f.small_bits), f.small_bits);
    return (base + static_cast<std::uint32_t>(diff)) & mask(f.bits);
  }
  return in.read(f.bits);
}

}  // namespace

void encode_delta(const Schema& schema, const Snapshot* baseline, const Snapshot& current, BitWriter& out) {
  const std::size_t nf = schema.fields.size();
  auto masked = [&](const Entity& e) {
    Entity m = e;
    for (std::size_t f = 0; f < kMaxFields; ++f) m.values[f] = f < nf ? e.values[f] & mask(schema.fields[f].bits) : 0;
    return m;
  };
  // Records in id order: changed or new entities, and removed ones.
  struct Record {
    std::uint16_t id;
    const Entity* now;  // null: removed
  };
  std::vector<Record> records;
  std::size_t i = 0, j = 0;
  const Snapshot empty;
  const Snapshot& base = baseline ? *baseline : empty;
  while (i < current.size() || j < base.size()) {
    if (j == base.size() || (i < current.size() && current[i].id < base[j].id)) {
      records.push_back({current[i].id, &current[i]});
      ++i;
    } else if (i == current.size() || base[j].id < current[i].id) {
      records.push_back({base[j].id, nullptr});
      ++j;
    } else {
      if (masked(current[i]) != masked(base[j])) records.push_back({current[i].id, &current[i]});
      ++i;
      ++j;
    }
  }
  out.write_varint(static_cast<std::uint32_t>(records.size()));
  int prev = -1;
  for (const Record& r : records) {
    out.write_varint(static_cast<std::uint32_t>(r.id - prev - 1));
    prev = r.id;
    const Entity* old = find(&base, r.id);
    if (old) {
      out.write_bool(r.now != nullptr);
      if (!r.now) continue;
      for (std::size_t f = 0; f < nf; ++f) {
        const std::uint32_t v = r.now->values[f] & mask(schema.fields[f].bits);
        const std::uint32_t b = old->values[f] & mask(schema.fields[f].bits);
        out.write_bool(v != b);
        if (v != b) write_field(schema.fields[f], b, v, out);
      }
    } else {
      for (std::size_t f = 0; f < nf; ++f) out.write(r.now->values[f], schema.fields[f].bits);
    }
  }
}

std::optional<Snapshot> decode_delta(const Schema& schema, const Snapshot* baseline, BitReader& in) {
  const std::size_t nf = schema.fields.size();
  const Snapshot empty;
  const Snapshot& base = baseline ? *baseline : empty;
  const std::uint32_t count = in.read_varint();
  if (!in.ok() || count > kMaxEntities + base.size()) return std::nullopt;
  Snapshot out;
  out.reserve(base.size() + count);
  std::size_t j = 0;  // next baseline entity not yet copied
  int prev = -1;
  for (std::uint32_t r = 0; r < count; ++r) {
    const std::uint32_t gap = in.read_varint();
    if (!in.ok() || gap > 0xffffu) return std::nullopt;
    const int id = prev + 1 + static_cast<int>(gap);
    if (id > 0xffff) return std::nullopt;
    prev = id;
    while (j < base.size() && base[j].id < id) out.push_back(base[j++]);
    const bool in_base = j < base.size() && base[j].id == id;
    if (in_base) {
      const Entity& old = base[j++];
      if (!in.read_bool()) continue;  // removed
      Entity e = old;
      for (std::size_t f = 0; f < nf; ++f)
        if (in.read_bool()) e.values[f] = read_field(schema.fields[f], old.values[f] & mask(schema.fields[f].bits), in);
      out.push_back(e);
    } else {
      Entity e;
      e.id = static_cast<std::uint16_t>(id);
      for (std::size_t f = 0; f < nf; ++f) e.values[f] = in.read(schema.fields[f].bits);
      out.push_back(e);
    }
    if (!in.ok()) return std::nullopt;
  }
  while (j < base.size()) out.push_back(base[j++]);
  if (!in.ok() || out.size() > kMaxEntities) return std::nullopt;
  return out;
}

}  // namespace cosmic_frontier::net
