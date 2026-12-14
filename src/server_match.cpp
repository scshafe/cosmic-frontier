#include "cosmic_frontier/server_match.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cosmic_frontier {
namespace {

constexpr std::size_t kSentHistory = 32;  // updates kept per client as possible baselines

bool same_token(const Token& a, const Token& b) {
  std::uint8_t diff = 0;  // constant time
  for (std::size_t i = 0; i < a.size(); ++i) diff = static_cast<std::uint8_t>(diff | (a[i] ^ b[i]));
  return diff == 0;
}

}  // namespace

struct ServerMatch::Client {
  ConnId conn = 0;
  std::size_t seat = 0;
  std::vector<std::optional<std::pair<std::uint32_t, Input>>> pending;  // by step mod window
  std::uint32_t newest_input_step = 0;
  bool any_input = false;
  std::uint32_t next_seq = 1;
  std::uint32_t acked = 0;
  struct Sent {
    std::uint32_t seq = 0;
    net::Snapshot others;
    std::uint32_t version = 0;  // the match version it carried everything up to
  };
  std::array<Sent, kSentHistory> sent{};  // by seq mod
  std::uint32_t malformed = 0;
  struct Queued {
    std::uint16_t id = 0;
    GameEvent event;
    std::uint32_t first_seq = 0;  // the first update that carried it; 0: not sent yet
  };
  std::deque<Queued> events;  // repeated until an update carrying them is acknowledged
  std::uint16_t next_event_id = 0;
  std::vector<ShotEvent> shots;  // others' shots since the last update
};

ServerMatch::ServerMatch(const Level& level, const ServerMatchConfig& config)
    : config_(config), level_(level), level_hash_(level_hash(level)), world_(level, config.seats) {
  for (std::size_t s = 0; s < config.seats; ++s) world_.set_active(s, false);
  last_input_.resize(config.seats);
  health_.assign(config.seats, 0);
  respawn_step_.assign(config.seats, 0);
  next_fire_.assign(config.seats, 0);
  equipment_.assign(config.seats, slot_bit(Slot::Rifle));
  selected_.assign(config.seats, Slot::Rifle);
  occupant_.assign(config.seats, Occupant::Empty);
  brains_.resize(config.seats);
  rows_.assign(config.seats, SeatScore{});
  row_version_.assign(config.seats, 0);
  joined_.assign(config.seats, false);
  for (auto& p : past_) {
    p.feet.resize(config.seats);
    p.present.resize(config.seats);
  }
}

ServerMatch::Client* ServerMatch::client_at(std::size_t seat) {
  for (auto& c : clients_)
    if (c->seat == seat) return c.get();
  return nullptr;
}

void ServerMatch::place_at_spawn(std::size_t seat) {
  std::vector<std::array<float, 3>> others;
  for (std::size_t s = 0; s < config_.seats; ++s)
    if (s != seat && world_.player(s).active) {
      const auto& p = world_.player(s);
      others.push_back({p.pos[0], p.pos[1], p.pos[2]});
    }
  world_.set_active(seat, true);  // at the seat's own spot (spawn points shared by several seats are spread out)
  const std::size_t spawn = farthest_spawn(level_, others, seat);
  // Decision 3: the spawn point farthest from everyone, unless even that one
  // is taken (more players than spawn points): then the seat's own spot.
  const auto& sp = level_.spawns[spawn];
  float nearest = 1e9f;
  for (const auto& o : others) {
    const float dx = sp.pos[0] * 0.01f - o[0], dy = sp.pos[1] * 0.01f - o[1], dz = sp.pos[2] * 0.01f - o[2];
    nearest = std::min(nearest, dx * dx + dy * dy + dz * dz);
  }
  constexpr float kFree = 3 * kPlayerRadius;
  if (nearest >= kFree * kFree) world_.spawn_at(seat, spawn);
  health_[seat] = kMaxHealth;
  equipment_[seat] = slot_bit(Slot::Rifle);
  selected_[seat] = Slot::Rifle;
}

ServerMatch::~ServerMatch() = default;

std::size_t ServerMatch::players() const { return clients_.size(); }

std::size_t ServerMatch::bots() const {
  return static_cast<std::size_t>(std::count(occupant_.begin(), occupant_.end(), Occupant::Bot));
}

std::size_t ServerMatch::seated() const {
  return static_cast<std::size_t>(config_.seats - static_cast<std::size_t>(
                                                      std::count(occupant_.begin(), occupant_.end(), Occupant::Empty)));
}

void ServerMatch::bump_row(std::size_t seat) { row_version_[seat] = ++version_; }
void ServerMatch::bump_phase() { ++version_; }

// A seat just taken: in the world at a spawn point, or, on the end screen,
// out of it until the next match.
void ServerMatch::seat_player(std::size_t seat) {
  const auto next = static_cast<std::uint32_t>(world_.steps());
  // Through the lobby, a person coming back keeps their score.
  const bool returning = config_.single_match && occupant_[seat] == Occupant::Human && rows_[seat].present;
  if (!returning) rows_[seat] = SeatScore{true, occupant_[seat] == Occupant::Bot, 0, 0};
  bump_row(seat);
  if (phase_ == MatchPhase::Ended) {
    world_.set_active(seat, false);
    health_[seat] = 0;
    respawn_step_[seat] = phase_end_;
  } else {
    place_at_spawn(seat);
  }
  next_fire_[seat] = next;
  last_input_[seat] = Input{0, world_.player(seat).yaw, 0, 0};
}

void ServerMatch::free_seat(std::size_t seat) {
  std::erase_if(flights_, [seat](const Flight& f) { return f.bolt.shooter == seat; });
  const bool keep_row = config_.single_match && occupant_[seat] == Occupant::Human;  // the seat is held
  occupant_[seat] = Occupant::Empty;
  brains_[seat].reset();
  world_.set_active(seat, false);
  health_[seat] = 0;
  equipment_[seat] = slot_bit(Slot::Rifle);
  if (keep_row) return;
  rows_[seat] = SeatScore{};
  bump_row(seat);
}

void ServerMatch::assign(ConnId conn, std::size_t seat) {
  if (seat >= config_.seats) return;
  std::erase_if(assigned_, [&](const auto& a) { return a.first == conn || a.second == seat; });
  if (assigned_.size() < 256) assigned_.emplace_back(conn, seat);
}

void ServerMatch::add_bot(std::size_t seat) {
  occupant_[seat] = Occupant::Bot;
  ++stats_.bots_added;
  brains_[seat] = std::make_unique<WanderBot>(config_.bot_seed * 1000003u + stats_.bots_added * 7919u + seat, level_);
  seat_player(seat);
}

void ServerMatch::remove_bot(std::size_t seat) { free_seat(seat); }

// Bots fill the match up to `fill` players while someone plays.
void ServerMatch::manage_bots() {
  const std::size_t humans = clients_.size();
  const std::size_t room = config_.seats - std::min(config_.seats, config_.reserved);  // seats bots may use
  const std::size_t want =
      config_.single_match ? std::min(room, config_.fill)
      : humans == 0        ? 0
                           : std::min(room, std::min(config_.seats, std::max(config_.fill, humans)) - humans);
  std::size_t have = bots();
  for (std::size_t s = config_.seats; s-- > 0 && have > want;)
    if (occupant_[s] == Occupant::Bot) {
      remove_bot(s);
      --have;
    }
  for (std::size_t s = config_.reserved; s < config_.seats && have < want; ++s)
    if (occupant_[s] == Occupant::Empty) {
      add_bot(s);
      ++have;
    }
}

void ServerMatch::begin_match(std::uint32_t next) {
  ++stats_.matches_begun;
  phase_ = MatchPhase::Playing;
  phase_end_ = config_.time_limit_steps ? next + config_.time_limit_steps : 0;
  bump_phase();
  for (std::size_t s = 0; s < config_.seats; ++s) {
    if (occupant_[s] == Occupant::Empty || (rows_[s].kills == 0 && rows_[s].deaths == 0)) continue;
    rows_[s].kills = rows_[s].deaths = 0;
    bump_row(s);
  }
}

// The end screen: everyone out of the world until the next match.
void ServerMatch::end_match(std::uint32_t next) {
  flights_.clear();
  pickup_wait_ = 0;
  ++stats_.matches_ended;
  phase_ = MatchPhase::Ended;
  phase_end_ = next + config_.end_steps;
  bump_phase();
  for (std::size_t s = 0; s < config_.seats; ++s) {
    if (occupant_[s] == Occupant::Empty) continue;
    world_.set_active(s, false);
    health_[s] = 0;
    equipment_[s] = slot_bit(Slot::Rifle);
    respawn_step_[s] = phase_end_;
  }
}

void ServerMatch::wait_for_players() {
  phase_ = MatchPhase::Waiting;
  phase_end_ = 0;
  bump_phase();
}

void ServerMatch::update_phase(std::uint32_t next) {
  if (config_.single_match) {
    if (end_ != MatchEnd::None) return;
    const std::size_t people = clients_.size();
    // Everyone gone, for a while, after someone came: abandoned.
    if (first_join_ && people == 0) {
      if (!nobody_since_) nobody_since_ = next;
      if (next - *nobody_since_ >= config_.abandon_steps) {
        end_ = MatchEnd::Abandoned;
        return;
      }
    } else {
      nobody_since_.reset();
    }
    switch (phase_) {
      case MatchPhase::Waiting: {
        const auto reserved_end = joined_.begin() + static_cast<std::ptrdiff_t>(std::min(config_.reserved, joined_.size()));
        const auto arrived = static_cast<std::size_t>(std::count(joined_.begin(), reserved_end, true));
        if (!first_join_) {
          if (next >= config_.no_show_steps) end_ = MatchEnd::NoShow;
        } else if (arrived >= config_.reserved || next - *first_join_ >= config_.start_wait_steps) {
          begin_match(next);
        }
        break;
      }
      case MatchPhase::Playing:
        if (phase_end_ != 0 && static_cast<std::int32_t>(next - phase_end_) >= 0) end_match(next);
        break;
      case MatchPhase::Ended:
        if (static_cast<std::int32_t>(next - phase_end_) >= 0) end_ = MatchEnd::Completed;
        break;
    }
    return;
  }
  const bool enough = seated() >= 2;
  switch (phase_) {
    case MatchPhase::Waiting:
      if (enough) begin_match(next);
      break;
    case MatchPhase::Playing:
      if (!enough) wait_for_players();
      else if (phase_end_ != 0 && static_cast<std::int32_t>(next - phase_end_) >= 0) end_match(next);
      break;
    case MatchPhase::Ended:
      if (static_cast<std::int32_t>(next - phase_end_) < 0) break;
      if (enough) begin_match(next);
      else wait_for_players();
      break;
  }
}

ServerMatch::Client* ServerMatch::find(ConnId conn) {
  for (auto& c : clients_)
    if (c->conn == conn) return c.get();
  return nullptr;
}

void ServerMatch::bad(ConnId conn) {
  ++stats_.malformed;
  std::uint32_t count = 0;
  if (Client* c = find(conn)) {
    count = ++c->malformed;
  } else {
    auto it = std::find(strikes_conn_.begin(), strikes_conn_.end(), conn);
    if (it == strikes_conn_.end()) {
      if (strikes_conn_.size() >= 1024) {  // bounded: forget the oldest
        strikes_conn_.erase(strikes_conn_.begin());
        strikes_count_.erase(strikes_count_.begin());
      }
      strikes_conn_.push_back(conn);
      strikes_count_.push_back(0);
      it = strikes_conn_.end() - 1;
    }
    count = ++strikes_count_[static_cast<std::size_t>(it - strikes_conn_.begin())];
  }
  if (count == config_.malformed_limit) {
    ++stats_.dropped;
    disconnects_.push_back(conn);
    on_disconnect(conn);
  }
}

void ServerMatch::on_message(ConnId conn, bool reliable, std::span<const std::uint8_t> data) {
  auto type = message_type(data);
  Client* c = find(conn);
  if (type == MsgType::Hello && reliable && !c) return hello(conn, data);
  if (type == MsgType::Inputs && !reliable && c) return inputs(*c, data);
  bad(conn);
}

void ServerMatch::hello(ConnId conn, std::span<const std::uint8_t> data) {
  auto h = decode_hello(data);
  if (!h) return bad(conn);
  auto refuse = [&](RefuseReason why) {
    ++stats_.refused;
    outgoing_.push_back({conn, true, encode_refused(why)});
  };
  if (h->version != kProtocolVersion) return refuse(RefuseReason::Version);
  std::size_t seat = config_.seats;
  const auto given = std::find_if(assigned_.begin(), assigned_.end(), [&](const auto& a) { return a.first == conn; });
  if (given != assigned_.end()) {
    // The lobby's seat, its token already checked.
    seat = given->second;
    assigned_.erase(given);
    if (occupant_[seat] == Occupant::Bot) remove_bot(seat);
    if (occupant_[seat] != Occupant::Empty) return refuse(RefuseReason::Full);
  } else {
    // Through the lobby, a seat comes only from the lobby (assign()): no shared token.
    if (config_.single_match || config_.reserved >= config_.seats || !same_token(h->token, config_.token))
      return refuse(RefuseReason::Token);
    // A free seat; when there is none, the last bot's (a bot gives way to a person).
    seat = config_.reserved;
    while (seat < config_.seats && occupant_[seat] != Occupant::Empty) ++seat;
    if (seat == config_.seats) {
      for (std::size_t s = config_.seats; s-- > config_.reserved;)
        if (occupant_[s] == Occupant::Bot) {
          remove_bot(s);
          seat = s;
          break;
        }
    }
    if (seat == config_.seats) return refuse(RefuseReason::Full);
  }

  auto c = std::make_unique<Client>();
  c->conn = conn;
  c->seat = seat;
  c->pending.resize(config_.input_window);
  occupant_[seat] = Occupant::Human;
  seat_player(seat);
  joined_[seat] = true;
  if (!first_join_) first_join_ = static_cast<std::uint32_t>(world_.steps());
  Welcome w;
  w.seat = static_cast<std::uint8_t>(seat);
  w.seats = static_cast<std::uint8_t>(config_.seats);
  w.level_hash = level_hash_;
  w.next_step = static_cast<std::uint32_t>(world_.steps());
  w.steps_per_update = config_.steps_per_update;
  outgoing_.push_back({conn, true, encode(w)});
  clients_.push_back(std::move(c));
}

void ServerMatch::inputs(Client& c, std::span<const std::uint8_t> data) {
  auto m = decode_inputs(data);
  if (!m) return bad(c.conn);
  ++stats_.input_messages;
  stats_.input_bytes += data.size();
  if (m->ack >= c.next_seq) return bad(c.conn);
  c.acked = std::max(c.acked, m->ack);
  const auto now = static_cast<std::uint32_t>(world_.steps());
  for (std::size_t i = 0; i < m->inputs.size(); ++i) {
    const std::uint32_t step = m->first_step + static_cast<std::uint32_t>(i);
    const auto ahead = static_cast<std::int32_t>(step - now);
    // The newest step heard of, used or not: a client whose inputs all come
    // too late must still be told how late, or its clock never catches up.
    if (!c.any_input || static_cast<std::int32_t>(step - c.newest_input_step) > 0) c.newest_input_step = step;
    c.any_input = true;
    if (ahead < 0) {
      ++stats_.inputs_late;
      continue;
    }
    if (static_cast<std::uint32_t>(ahead) >= config_.input_window) {
      ++stats_.inputs_far;
      continue;
    }
    auto& slot = c.pending[step % config_.input_window];
    if (!slot || slot->first != step) slot = std::make_pair(step, m->inputs[i]);  // the first copy wins
  }
}

void ServerMatch::on_disconnect(ConnId conn) {
  std::erase_if(assigned_, [&](const auto& a) { return a.first == conn; });
  auto it = std::find_if(clients_.begin(), clients_.end(), [&](const auto& c) { return c->conn == conn; });
  if (it == clients_.end()) return;
  const std::size_t seat = (*it)->seat;
  clients_.erase(it);
  free_seat(seat);
}

void ServerMatch::step() {
  const auto now = static_cast<std::uint32_t>(world_.steps());
  std::vector<Input> inputs(config_.seats);
  for (auto& c : clients_) {
    auto& slot = c->pending[now % config_.input_window];
    if (slot && slot->first == now) {
      last_input_[c->seat] = slot->second;
      ++stats_.inputs_used;
    } else {
      ++stats_.inputs_missing;
    }
    slot.reset();
    inputs[c->seat] = last_input_[c->seat];
  }
  // Bots see everyone where they are now.
  std::vector<SeenPlayer> seen;
  for (std::size_t s = 0; s < config_.seats; ++s) {
    if (occupant_[s] != Occupant::Bot) continue;
    if (world_.player(s).active) {
      seen.clear();
      for (std::size_t o = 0; o < config_.seats; ++o)
        if (o != s && world_.player(o).active) seen.push_back({o, world_.player(o)});
      last_input_[s] = brains_[s]->think(world_.player(s), seen, &world_);
      if (equipment_[s] & slot_bit(Slot::Plasma)) last_input_[s].selected = Slot::Plasma;
      last_input_[s].view_delay = 0;
    }
    inputs[s] = last_input_[s];
  }
  if (phase_ != MatchPhase::Ended) fire(inputs, now);
  world_.step(inputs);
  if (phase_ != MatchPhase::Ended) collect();
  respawns(now + 1);
  manage_bots();
  update_phase(now + 1);
  record_history(now);
  if (world_.steps() % config_.steps_per_update == 0) send_updates();
}

void ServerMatch::record_history(std::uint32_t step) {
  Past& p = past_[step % past_.size()];
  p.step = step;
  p.valid = true;
  for (std::size_t s = 0; s < config_.seats; ++s) {
    const PlayerState& st = world_.player(s);
    p.feet[s] = {st.pos[0], st.pos[1], st.pos[2]};
    p.present[s] = st.active;
  }
}

void ServerMatch::collect() {
  if (!level_.plasma) return;
  if (pickup_wait_ > 0 && --pickup_wait_ > 0) return;
  const auto& point = *level_.plasma;
  float nearest = 1.0f;  // within a metre of the pad; seat order breaks ties
  std::size_t winner = config_.seats;
  for (std::size_t s = 0; s < config_.seats; ++s) {
    const auto& p = world_.player(s);
    if (!p.active || (equipment_[s] & slot_bit(Slot::Plasma))) continue;
    float d = 0;
    for (int i = 0; i < 3; ++i) {
      const float x = p.pos[i] - point[i] * 0.01f;
      d += x * x;
    }
    if (d < nearest) {
      nearest = d;
      winner = s;
    }
  }
  if (winner != config_.seats) {
    equipment_[winner] |= slot_bit(Slot::Plasma);
    pickup_wait_ = kPickupReturn;
  }
}

void ServerMatch::fire(const std::vector<Input>& inputs, std::uint32_t now) {
  struct Hit {
    std::size_t shooter, victim;
    int damage;
    bool head;
  };
  std::vector<Hit> hits;
  auto past = [&](std::uint32_t step) -> const Past* {
    const Past& p = past_[step % past_.size()];
    return p.valid && p.step == step ? &p : nullptr;
  };
  for (std::size_t s = 0; s < config_.seats; ++s) {
    const Input& in = inputs[s];
    selected_[s] = equipment_[s] & slot_bit(in.selected) ? in.selected : Slot::Rifle;
    if (!world_.player(s).active || !in.held(kFire) || static_cast<std::int32_t>(now - next_fire_[s]) < 0) continue;
    ++stats_.shots;
    const auto origin = eye_position(world_.player(s));
    const auto dir = aim_direction(in.yaw, in.pitch);
    if (selected_[s] == Slot::Plasma) {
      next_fire_[s] = now + kPlasmaCooldownSteps;
      ++stats_.plasma_shots;
      flights_.push_back({{static_cast<std::uint8_t>(s), next_bolt_++, origin}, dir});
      continue;
    }
    next_fire_[s] = now + kRifleCooldownSteps;
    float best = world_.level_ray(origin.data(), dir.data(), kRifleRange);

    // Where the shooter saw the others: the state after step `view`, between
    // two kept steps. The newest kept step is now - 1 (the world as it is).
    const double delay = std::min(static_cast<double>(in.view_delay) / kViewDelayPerStep,
                                  static_cast<double>(kRewindLimitSteps));
    const double view = std::max(0.0, static_cast<double>(now) - 1.0 - std::max(0.0, delay - 1.0));
    const auto k0 = static_cast<std::uint32_t>(std::floor(view));
    const double t = view - k0;
    const Past* p0 = past(k0);
    const Past* p1 = t > 0 ? past(k0 + 1) : p0;
    stats_.rewound_steps += now - 1 - k0;

    std::optional<std::size_t> victim;
    bool head = false;
    for (std::size_t v = 0; v < config_.seats; ++v) {
      if (v == s || !world_.player(v).active) continue;
      std::array<float, 3> feet;
      if (p0 && p1) {
        if (!p0->present[v] || !p1->present[v]) continue;  // not there at the time the shooter saw
        for (int i = 0; i < 3; ++i)
          feet[static_cast<std::size_t>(i)] = static_cast<float>(
              p0->feet[v][static_cast<std::size_t>(i)] +
              (p1->feet[v][static_cast<std::size_t>(i)] - p0->feet[v][static_cast<std::size_t>(i)]) * t);
      } else {  // the match has just begun: nothing kept yet
        const auto& st = world_.player(v);
        feet = {st.pos[0], st.pos[1], st.pos[2]};
      }
      if (auto h = ray_capsule(origin, dir, best, feet)) {
        best = h->distance;
        victim = v;
        head = h->head;
      }
    }
    ShotEvent shot;
    shot.shooter = static_cast<std::uint8_t>(s);
    for (int i = 0; i < 3; ++i)
      shot.end[static_cast<std::size_t>(i)] = origin[static_cast<std::size_t>(i)] + dir[static_cast<std::size_t>(i)] * best;
    for (auto& c : clients_)
      if (c->seat != s && c->shots.size() < kMaxShotsPerUpdate) c->shots.push_back(shot);
    if (victim) hits.push_back({s, *victim, head ? kRifleHeadDamage : kRifleDamage, head});
  }
  // Sweep each bolt over this step against current positions, without rifle rewind.
  std::erase_if(flights_, [&](Flight& f) {
    auto& pos = f.bolt.pos;
    const auto& dir = f.direction;
    float best = world_.level_ray(pos.data(), dir.data(), kPlasmaTravel);
    std::optional<std::size_t> victim;
    for (std::size_t v = 0; v < config_.seats; ++v) {
      const auto& p = world_.player(v);
      if (!p.active || v == f.bolt.shooter) continue;
      if (auto hit = ray_capsule(pos, dir, best, {p.pos[0], p.pos[1], p.pos[2]})) {
        best = hit->distance;
        victim = v;
      }
    }
    if (victim) hits.push_back({f.bolt.shooter, *victim, kPlasmaDamage, false});
    if (victim || best < kPlasmaTravel || --f.remaining == 0) return true;
    for (int i = 0; i < 3; ++i) pos[i] += dir[i] * kPlasmaTravel;
    return false;
  });
  // Damage after every shot of the step is judged.
  for (const Hit& h : hits) {
    if (health_[h.victim] <= 0) continue;  // already down this step
    ++stats_.hits;
    if (h.head) ++stats_.head_hits;
    if (config_.damage) health_[h.victim] = std::max(0, health_[h.victim] - h.damage);
    const GameEvent hit{EventType::Hit, static_cast<std::uint8_t>(h.shooter), static_cast<std::uint8_t>(h.victim),
                        static_cast<std::uint8_t>(h.damage), h.head};
    if (Client* c = client_at(h.shooter)) queue_event(*c, hit);
    if (Client* c = client_at(h.victim)) queue_event(*c, hit);
    if (health_[h.victim] == 0) {
      ++stats_.kills;
      world_.set_active(h.victim, false);
      equipment_[h.victim] = slot_bit(Slot::Rifle);
      respawn_step_[h.victim] = now + 1 + kRespawnSteps;
      broadcast({EventType::Kill, static_cast<std::uint8_t>(h.shooter), static_cast<std::uint8_t>(h.victim), 0, h.head});
      if (phase_ == MatchPhase::Playing) {
        SeatScore& k = rows_[h.shooter];
        SeatScore& v = rows_[h.victim];
        if (k.kills < 255) ++k.kills;
        if (v.deaths < 255) ++v.deaths;
        bump_row(h.shooter);
        bump_row(h.victim);
      }
    }
  }
  // Every take-down of the step counts before the limit is checked.
  if (phase_ == MatchPhase::Playing && config_.score_limit != 0)
    for (std::size_t s = 0; s < config_.seats; ++s)
      if (occupant_[s] != Occupant::Empty && rows_[s].kills >= config_.score_limit) {
        end_match(now + 1);
        break;
      }
}

void ServerMatch::respawns(std::uint32_t next) {
  for (std::size_t s = 0; s < config_.seats; ++s) {
    if (occupant_[s] == Occupant::Empty) continue;
    if (world_.player(s).active || static_cast<std::int32_t>(next - respawn_step_[s]) < 0) continue;
    place_at_spawn(s);
    next_fire_[s] = next;
  }
}

void ServerMatch::queue_event(Client& c, const GameEvent& e) {
  if (c.events.size() >= kMaxEventsPerUpdate) c.events.pop_front();  // never confirmed for a long time
  c.events.push_back({c.next_event_id++, e, 0});
}

void ServerMatch::broadcast(const GameEvent& e) {
  for (auto& c : clients_) queue_event(*c, e);
}

void ServerMatch::send_updates() {
  // Everyone's entity once; each client's list leaves out its own seat.
  std::vector<net::Entity> all;
  for (std::size_t s = 0; s < config_.seats; ++s)
    if (world_.player(s).active) {
      auto p = world_.player(s);
      p.selected = selected_[s];
      all.push_back(player_entity(s, p));
    }
  const auto next = static_cast<std::uint32_t>(world_.steps());
  for (auto& c : clients_) {
    UpdateMsg m;
    m.seq = c->next_seq++;
    m.last_step = next - 1;
    const auto lead = c->any_input ? static_cast<std::int32_t>(c->newest_input_step - next) : -128;
    m.input_lead = static_cast<std::int8_t>(std::clamp(lead, -128, 127));
    const std::size_t seat = c->seat;
    m.equipment = equipment_[seat];
    m.pickup = level_.plasma && !pickup_wait_ && phase_ != MatchPhase::Ended;
    for (const Flight& f : flights_) m.bolts.push_back(f.bolt);
    m.health = static_cast<std::uint8_t>(health_[seat]);
    m.has_own = health_[seat] > 0;
    if (m.has_own) m.own = own_state(world_.player(seat));
    else m.respawn_in = static_cast<std::uint8_t>(std::clamp<std::int32_t>(
             static_cast<std::int32_t>(respawn_step_[seat] - next), 0, 255));
    // Events: drop the confirmed ones, send the rest (again).
    while (!c->events.empty() && c->events.front().first_seq != 0 && c->events.front().first_seq <= c->acked)
      c->events.pop_front();
    if (!c->events.empty()) m.first_event_id = c->events.front().id;
    for (auto& q : c->events) {
      if (q.first_seq == 0) q.first_seq = m.seq;
      m.events.push_back(q.event);
    }
    m.shots = std::move(c->shots);
    c->shots.clear();
    // The match: what changed since the update this client last confirmed.
    const auto& confirmed = c->sent[c->acked % kSentHistory];
    const std::uint32_t known = c->acked != 0 && confirmed.seq == c->acked ? confirmed.version : 0;
    if (version_ > known) {  // version_ is the newest of the phase's and every row's
      MatchInfo info;
      info.phase = phase_;
      info.phase_end = phase_end_;
      info.score_limit = config_.score_limit;
      info.single = config_.single_match;
      for (std::size_t s = 0; s < config_.seats; ++s)
        if (row_version_[s] > known) info.rows.emplace_back(static_cast<std::uint8_t>(s), rows_[s]);
      m.match = std::move(info);
    }
    for (const auto& e : all)
      if (e.id != c->seat + 1) m.others.push_back(e);
    const net::Snapshot* baseline = nullptr;
    const auto& entry = c->sent[c->acked % kSentHistory];
    if (c->acked != 0 && entry.seq == c->acked && m.seq - c->acked < 64) {
      baseline = &entry.others;
      m.baseline_seq = c->acked;
    }
    auto bytes = encode(m, baseline);
    ++stats_.updates_sent;
    stats_.update_bytes += bytes.size();
    outgoing_.push_back({c->conn, false, std::move(bytes)});
    c->sent[m.seq % kSentHistory] = {m.seq, std::move(m.others), version_};
  }
}

std::vector<Outgoing> ServerMatch::take_outgoing() { return std::exchange(outgoing_, {}); }
std::vector<ConnId> ServerMatch::take_disconnects() { return std::exchange(disconnects_, {}); }

}  // namespace cosmic_frontier
