#include "cosmic_frontier/protocol.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

#include "cosmic_frontier/net/bits.hpp"

namespace cosmic_frontier {
namespace {

using net::BitReader;
using net::BitWriter;

constexpr int kPosBits = 18;      // others: 1/64 m
constexpr int kOwnPosBits = 21;   // own: 1/512 m, within 2 km
constexpr int kOwnVelBits = 16;   // own: 1/256 m/s, within 128 m/s
constexpr int kFuelBits = 7;      // own: boost fuel, 0..kBoostFuelSteps
static_assert(kBoostFuelSteps < (1 << kFuelBits));
constexpr int kBaselineBits = 6;  // baseline_seq = seq - (1..63)
constexpr float kOthersPosScale = 64.0f;
constexpr int kSeatBits = 6;      // kMaxPlayers = 64
constexpr int kSlotBits = std::bit_width(static_cast<unsigned>(kSlotCount - 1));
static_assert(kSlotCount <= 8);
static_assert(kMaxPlayers == 1u << kSeatBits);

std::int32_t clamp_bits(std::int32_t v, int bits) {
  const std::int32_t lim = 1 << (bits - 1);
  return v < -lim ? -lim : v >= lim ? lim - 1 : v;
}

void put16(std::vector<std::uint8_t>& b, std::uint16_t v) {
  b.push_back(static_cast<std::uint8_t>(v));
  b.push_back(static_cast<std::uint8_t>(v >> 8));
}
void put32(std::vector<std::uint8_t>& b, std::uint32_t v) {
  for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
std::uint16_t get16(std::span<const std::uint8_t> b, std::size_t at) {
  return static_cast<std::uint16_t>(b[at] | (b[at + 1] << 8));
}
std::uint32_t get32(std::span<const std::uint8_t> b, std::size_t at) {
  std::uint32_t v = 0;
  for (int i = 0; i < 4; ++i) v |= static_cast<std::uint32_t>(b[at + i]) << (8 * i);
  return v;
}

bool decode_header(BitReader& in, UpdateMsg& m) {
  m.seq = in.read_varint();
  const std::uint32_t back = in.read(kBaselineBits);
  m.baseline_seq = back ? m.seq - back : 0;
  m.last_step = in.read(32);
  m.input_lead = static_cast<std::int8_t>(net::from_bits(in.read(8), 8));
  m.has_own = in.read_bool();
  if (back > m.seq || m.seq == 0) in.fail();
  return in.ok();
}

}  // namespace

std::optional<Token> parse_token(std::string_view text) {
  Token t{};
  if (text.size() == 32) {
    auto nibble = [](char c) -> int {
      if (c >= '0' && c <= '9') return c - '0';
      if (c >= 'a' && c <= 'f') return c - 'a' + 10;
      if (c >= 'A' && c <= 'F') return c - 'A' + 10;
      return -1;
    };
    for (std::size_t i = 0; i < 16; ++i) {
      const int hi = nibble(text[2 * i]), lo = nibble(text[2 * i + 1]);
      if (hi < 0 || lo < 0) return std::nullopt;
      t[i] = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    return t;
  }
  if (text.size() == 43) {  // 256 bits: 42 full sextets and 4 bits of a last one
    auto sextet = [](char c) -> int {
      if (c >= 'A' && c <= 'Z') return c - 'A';
      if (c >= 'a' && c <= 'z') return c - 'a' + 26;
      if (c >= '0' && c <= '9') return c - '0' + 52;
      if (c == '-') return 62;
      if (c == '_') return 63;
      return -1;
    };
    std::uint32_t acc = 0;
    int bits = 0;
    std::size_t out = 0;
    for (char c : text) {
      const int v = sextet(c);
      if (v < 0) return std::nullopt;
      acc = (acc << 6) | static_cast<std::uint32_t>(v);
      bits += 6;
      if (bits >= 8) {
        bits -= 8;
        t[out++] = static_cast<std::uint8_t>(acc >> bits);
        acc &= (1u << bits) - 1;
      }
    }
    if (out != 32 || acc != 0) return std::nullopt;  // the 2 bits left over must be zero (canonical form)
    return t;
  }
  return std::nullopt;
}

const net::Schema& player_schema() {
  static const net::Schema schema{{
      {kPosBits, 7}, {kPosBits, 7}, {kPosBits, 7},  // x, y, z
      {8, 4},                                       // yaw: aim moves a little most updates
      {8, 4},                                       // pitch
      {1, 0},                                       // on ground
      {1, 0},                                       // boosting (the jet flame)
      {kSlotBits, 0},                               // equipped slot
  }};
  return schema;
}

net::Entity player_entity(std::size_t seat, const PlayerState& p) {
  net::Entity e;
  e.id = static_cast<std::uint16_t>(seat + 1);
  for (int i = 0; i < 3; ++i)
    e.values[i] = net::to_bits(clamp_bits(static_cast<std::int32_t>(std::lround(p.pos[i] * kOthersPosScale)), kPosBits),
                               kPosBits);
  e.values[3] = static_cast<std::uint32_t>(p.yaw >> 8);
  e.values[4] = static_cast<std::uint32_t>(static_cast<std::uint16_t>(p.pitch) >> 8) & 0xff;
  e.values[5] = p.on_ground ? 1u : 0u;
  e.values[6] = p.boosting ? 1u : 0u;
  e.values[7] = static_cast<unsigned>(p.selected);
  return e;
}

PlayerState player_from_entity(const net::Entity& e) {
  PlayerState p;
  for (int i = 0; i < 3; ++i) p.pos[i] = static_cast<float>(net::from_bits(e.values[i], kPosBits)) / kOthersPosScale;
  p.yaw = static_cast<std::uint16_t>(e.values[3] << 8);
  p.pitch = static_cast<std::int16_t>(static_cast<std::uint16_t>(e.values[4] << 8));
  p.on_ground = e.values[5] != 0;
  p.boosting = e.values[6] != 0;
  p.selected = static_cast<Slot>(e.values[7]);
  return p;
}

OwnState own_state(const PlayerState& p) {
  OwnState o;
  for (int i = 0; i < 3; ++i) {
    o.pos[i] = clamp_bits(static_cast<std::int32_t>(std::lround(p.pos[i] / kPositionQuantum)), kOwnPosBits);
    o.vel[i] = clamp_bits(static_cast<std::int32_t>(std::lround(p.vel[i] / kVelocityQuantum)), kOwnVelBits);
  }
  o.on_ground = p.on_ground;
  o.fuel = p.fuel;
  return o;
}

PlayerState player_from_own(const OwnState& o, std::uint16_t yaw, std::int16_t pitch) {
  PlayerState p;
  for (int i = 0; i < 3; ++i) {
    p.pos[i] = static_cast<float>(o.pos[i]) * kPositionQuantum;
    p.vel[i] = static_cast<float>(o.vel[i]) * kVelocityQuantum;
  }
  p.on_ground = o.on_ground;
  p.fuel = o.fuel;
  p.yaw = yaw;
  p.pitch = pitch;
  return p;
}

std::optional<MsgType> message_type(std::span<const std::uint8_t> msg) {
  if (msg.empty() || msg[0] < 1 || msg[0] > 5) return std::nullopt;
  return static_cast<MsgType>(msg[0]);
}

std::vector<std::uint8_t> encode(const Hello& m) {
  std::vector<std::uint8_t> b{static_cast<std::uint8_t>(MsgType::Hello)};
  put16(b, m.version);
  b.insert(b.end(), m.token.begin(), m.token.end());
  return b;
}

std::optional<Hello> decode_hello(std::span<const std::uint8_t> msg) {
  if (msg.size() != 3 + kTokenBytes || msg[0] != static_cast<std::uint8_t>(MsgType::Hello)) return std::nullopt;
  Hello m;
  m.version = get16(msg, 1);
  for (std::size_t i = 0; i < kTokenBytes; ++i) m.token[i] = msg[3 + i];
  return m;
}

std::vector<std::uint8_t> encode(const Welcome& m) {
  std::vector<std::uint8_t> b{static_cast<std::uint8_t>(MsgType::Welcome)};
  put16(b, m.version);
  b.push_back(m.seat);
  b.push_back(m.seats);
  put32(b, static_cast<std::uint32_t>(m.level_hash));
  put32(b, static_cast<std::uint32_t>(m.level_hash >> 32));
  put32(b, m.next_step);
  b.push_back(m.steps_per_update);
  return b;
}

std::optional<Welcome> decode_welcome(std::span<const std::uint8_t> msg) {
  if (msg.size() != 18 || msg[0] != static_cast<std::uint8_t>(MsgType::Welcome)) return std::nullopt;
  Welcome m;
  m.version = get16(msg, 1);
  m.seat = msg[3];
  m.seats = msg[4];
  m.level_hash = get32(msg, 5) | (static_cast<std::uint64_t>(get32(msg, 9)) << 32);
  m.next_step = get32(msg, 13);
  m.steps_per_update = msg[17];
  if (m.seats == 0 || m.seats > kMaxPlayers || m.seat >= m.seats || m.steps_per_update == 0) return std::nullopt;
  return m;
}

std::vector<std::uint8_t> encode_refused(RefuseReason why) {
  return {static_cast<std::uint8_t>(MsgType::Refused), static_cast<std::uint8_t>(why)};
}

std::optional<RefuseReason> decode_refused(std::span<const std::uint8_t> msg) {
  if (msg.size() != 2 || msg[0] != static_cast<std::uint8_t>(MsgType::Refused) || msg[1] < 1 || msg[1] > 3)
    return std::nullopt;
  return static_cast<RefuseReason>(msg[1]);
}

std::vector<std::uint8_t> encode(const InputsMsg& m) {
  BitWriter w;
  w.write(static_cast<std::uint8_t>(MsgType::Inputs), 8);
  w.write_varint(m.ack);
  w.write(m.first_step, 32);
  w.write(static_cast<std::uint32_t>(m.inputs.size()), 4);
  for (const Input& in : m.inputs) {
    w.write(in.buttons, 8);
    w.write(static_cast<unsigned>(in.selected), kSlotBits);
    w.write(in.yaw, 16);
    w.write(static_cast<std::uint16_t>(in.pitch), 16);
    if (in.held(kFire)) w.write(in.view_delay, 8);
  }
  return w.finish();
}

std::optional<InputsMsg> decode_inputs(std::span<const std::uint8_t> msg) {
  BitReader r(msg);
  if (r.read(8) != static_cast<std::uint8_t>(MsgType::Inputs)) return std::nullopt;
  InputsMsg m;
  m.ack = r.read_varint();
  m.first_step = r.read(32);
  const std::uint32_t n = r.read(4);
  if (!r.ok() || n == 0 || n > kMaxInputsPerPacket) return std::nullopt;
  for (std::uint32_t i = 0; i < n; ++i) {
    Input in;
    in.buttons = static_cast<std::uint8_t>(r.read(8));
    in.selected = static_cast<Slot>(r.read(kSlotBits));
    if (in.selected >= Slot::Count) return std::nullopt;
    in.yaw = static_cast<std::uint16_t>(r.read(16));
    in.pitch = static_cast<std::int16_t>(static_cast<std::uint16_t>(r.read(16)));
    if (in.pitch < -kPitchLimit || in.pitch > kPitchLimit) return std::nullopt;
    if (in.held(kFire)) in.view_delay = static_cast<std::uint8_t>(r.read(8));
    m.inputs.push_back(in);
  }
  if (!r.ok() || r.remaining() >= 8) return std::nullopt;  // only padding may follow
  return m;
}

std::vector<std::uint8_t> encode(const UpdateMsg& m, const net::Snapshot* baseline) {
  BitWriter w;
  w.write(static_cast<std::uint8_t>(MsgType::Update), 8);
  w.write_varint(m.seq);
  w.write(m.baseline_seq ? m.seq - m.baseline_seq : 0, kBaselineBits);
  w.write(m.last_step, 32);
  w.write(net::to_bits(m.input_lead, 8), 8);
  w.write_bool(m.has_own);
  if (m.has_own) {
    for (int i = 0; i < 3; ++i) w.write(net::to_bits(m.own.pos[i], kOwnPosBits), kOwnPosBits);
    for (int i = 0; i < 3; ++i) w.write(net::to_bits(m.own.vel[i], kOwnVelBits), kOwnVelBits);
    w.write_bool(m.own.on_ground);
    w.write(m.own.fuel, kFuelBits);
  }
  w.write(m.health, 7);
  if (m.health == 0) w.write(m.respawn_in, 8);
  net::encode_delta(player_schema(), baseline, m.others, w);
  w.write(m.equipment >> 1, kSlotCount - 1);  // everyone has the rifle
  w.write_bool(m.pickup);
  w.write_bool(!m.bolts.empty());
  if (!m.bolts.empty()) {
    w.write_varint(static_cast<unsigned>(m.bolts.size()));
    for (const auto& b : m.bolts) {
      w.write(b.shooter, kSeatBits);
      w.write(b.id, 16);
      for (float v : b.pos)
        w.write(net::to_bits(clamp_bits(static_cast<std::int32_t>(std::lround(v * kOthersPosScale)), kPosBits), kPosBits),
                kPosBits);
    }
  }
  w.write_bool(!m.shots.empty());
  if (!m.shots.empty()) {
    w.write_varint(static_cast<std::uint32_t>(m.shots.size()));
    for (const ShotEvent& e : m.shots) {
      w.write(e.shooter, kSeatBits);
      for (float v : e.end)
        w.write(net::to_bits(clamp_bits(static_cast<std::int32_t>(std::lround(v * kOthersPosScale)), kPosBits), kPosBits),
                kPosBits);
    }
  }
  w.write_bool(!m.events.empty());
  if (!m.events.empty()) {
    w.write_varint(static_cast<std::uint32_t>(m.events.size()));
    w.write(m.first_event_id, 16);
    for (const GameEvent& e : m.events) {
      w.write(static_cast<std::uint32_t>(e.type), 1);
      w.write(e.shooter, kSeatBits);
      w.write(e.victim, kSeatBits);
      if (e.type == EventType::Hit) w.write(e.damage, 7);
      w.write_bool(e.head);
    }
  }
  w.write_bool(m.match.has_value());
  if (m.match) {
    w.write(static_cast<std::uint32_t>(m.match->phase), 2);
    w.write(m.match->phase_end, 32);
    w.write(m.match->score_limit, 8);
    w.write_bool(m.match->single);
    w.write_varint(static_cast<std::uint32_t>(m.match->rows.size()));
    for (const auto& [seat, row] : m.match->rows) {
      w.write(seat, kSeatBits);
      w.write_bool(row.present);
      if (!row.present) continue;
      w.write_bool(row.bot);
      w.write(row.kills, 8);
      w.write(row.deaths, 8);
    }
  }
  return w.finish();
}

std::optional<UpdateMsg> peek_update(std::span<const std::uint8_t> msg) {
  BitReader r(msg);
  if (r.read(8) != static_cast<std::uint8_t>(MsgType::Update)) return std::nullopt;
  UpdateMsg m;
  if (!decode_header(r, m)) return std::nullopt;
  return m;
}

std::optional<UpdateMsg> decode_update(std::span<const std::uint8_t> msg, const net::Snapshot* baseline) {
  BitReader r(msg);
  if (r.read(8) != static_cast<std::uint8_t>(MsgType::Update)) return std::nullopt;
  UpdateMsg m;
  if (!decode_header(r, m)) return std::nullopt;
  if ((m.baseline_seq != 0) != (baseline != nullptr)) return std::nullopt;
  if (m.has_own) {
    for (int i = 0; i < 3; ++i) m.own.pos[i] = net::from_bits(r.read(kOwnPosBits), kOwnPosBits);
    for (int i = 0; i < 3; ++i) m.own.vel[i] = net::from_bits(r.read(kOwnVelBits), kOwnVelBits);
    m.own.on_ground = r.read_bool();
    m.own.fuel = static_cast<std::uint8_t>(r.read(kFuelBits));
    if (m.own.fuel > kBoostFuelSteps) return std::nullopt;
  }
  m.health = static_cast<std::uint8_t>(r.read(7));
  if (m.health > kMaxHealth) return std::nullopt;
  if (m.health == 0) m.respawn_in = static_cast<std::uint8_t>(r.read(8));
  auto others = net::decode_delta(player_schema(), baseline, r);
  if (!others || !r.ok()) return std::nullopt;
  for (const auto& e : *others)
    if (e.id == 0 || e.id > kMaxPlayers || e.values[7] >= kSlotCount) return std::nullopt;
  m.others = std::move(*others);
  m.equipment |= r.read(kSlotCount - 1) << 1;
  m.pickup = r.read_bool();
  if (r.read_bool()) {
    const auto n = r.read_varint();
    if (!r.ok() || !n || n > kMaxBolts) return std::nullopt;
    for (unsigned i = 0; i < n; ++i) {
      Bolt b;
      b.shooter = static_cast<std::uint8_t>(r.read(kSeatBits));
      b.id = static_cast<std::uint16_t>(r.read(16));
      for (float& v : b.pos) v = static_cast<float>(net::from_bits(r.read(kPosBits), kPosBits)) / kOthersPosScale;
      m.bolts.push_back(b);
    }
  }
  if (r.read_bool()) {
    const std::uint32_t n = r.read_varint();
    if (!r.ok() || n == 0 || n > kMaxShotsPerUpdate) return std::nullopt;
    for (std::uint32_t i = 0; i < n; ++i) {
      ShotEvent e;
      e.shooter = static_cast<std::uint8_t>(r.read(kSeatBits));
      for (float& v : e.end) v = static_cast<float>(net::from_bits(r.read(kPosBits), kPosBits)) / kOthersPosScale;
      m.shots.push_back(e);
    }
  }
  if (r.read_bool()) {
    const std::uint32_t n = r.read_varint();
    if (!r.ok() || n == 0 || n > kMaxEventsPerUpdate) return std::nullopt;
    m.first_event_id = static_cast<std::uint16_t>(r.read(16));
    for (std::uint32_t i = 0; i < n; ++i) {
      GameEvent e;
      e.type = static_cast<EventType>(r.read(1));
      e.shooter = static_cast<std::uint8_t>(r.read(kSeatBits));
      e.victim = static_cast<std::uint8_t>(r.read(kSeatBits));
      if (e.type == EventType::Hit) {
        e.damage = static_cast<std::uint8_t>(r.read(7));
        if (e.damage == 0 || e.damage > kMaxHealth) return std::nullopt;
      }
      e.head = r.read_bool();
      m.events.push_back(e);
    }
  }
  if (r.read_bool()) {
    MatchInfo info;
    const std::uint32_t phase = r.read(2);
    if (phase > static_cast<std::uint32_t>(MatchPhase::Ended)) return std::nullopt;
    info.phase = static_cast<MatchPhase>(phase);
    info.phase_end = r.read(32);
    info.score_limit = static_cast<std::uint8_t>(r.read(8));
    info.single = r.read_bool();
    const std::uint32_t n = r.read_varint();
    if (!r.ok() || n > kMaxPlayers) return std::nullopt;
    for (std::uint32_t i = 0; i < n; ++i) {
      const auto seat = static_cast<std::uint8_t>(r.read(kSeatBits));
      SeatScore row;
      row.present = r.read_bool();
      if (row.present) {
        row.bot = r.read_bool();
        row.kills = static_cast<std::uint8_t>(r.read(8));
        row.deaths = static_cast<std::uint8_t>(r.read(8));
      }
      info.rows.emplace_back(seat, row);
    }
    m.match = std::move(info);
  }
  if (!r.ok() || r.remaining() >= 8) return std::nullopt;
  return m;
}

std::vector<std::size_t> standings(const std::vector<SeatScore>& rows) {
  std::vector<std::size_t> order;
  for (std::size_t s = 0; s < rows.size(); ++s)
    if (rows[s].present) order.push_back(s);
  std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
    if (rows[a].kills != rows[b].kills) return rows[a].kills > rows[b].kills;
    return rows[a].deaths < rows[b].deaths;
  });
  return order;
}

std::vector<std::size_t> winners(const std::vector<SeatScore>& rows) {
  auto order = standings(rows);
  if (order.empty()) return order;
  const SeatScore& top = rows[order.front()];
  std::erase_if(order, [&](std::size_t s) { return rows[s].kills != top.kills || rows[s].deaths != top.deaths; });
  return order;
}

}  // namespace cosmic_frontier
