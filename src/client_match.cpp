#include "cosmic_frontier/client_match.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cosmic_frontier {
namespace {

constexpr double kStepMicros = 1'000'000.0 / kStepsPerSecond;
constexpr std::size_t kReceivedKept = 40;   // > the server's 32 baselines
constexpr std::int32_t kJumpIfOffBy = 8;    // steps of lead error that jump the clock
constexpr int kMaxStepsPerAdvance = 30;     // a stalled host catches up at most half a second at once

float distance(const OwnState& a, const OwnState& b) {
  float d = 0;
  for (int i = 0; i < 3; ++i) {
    const float x = static_cast<float>(a.pos[i] - b.pos[i]) * kPositionQuantum;
    d += x * x;
  }
  return std::sqrt(d);
}

std::uint16_t lerp_yaw(std::uint16_t a, std::uint16_t b, double t) {
  const auto diff = static_cast<std::int16_t>(static_cast<std::uint16_t>(b - a));
  return static_cast<std::uint16_t>(a + static_cast<std::int32_t>(std::lround(diff * t)));
}

}  // namespace

ClientMatch::ClientMatch(const Level& level, const ClientMatchConfig& config)
    : config_(config), level_(level), predicted_(config.history) {}

ClientMatch::~ClientMatch() = default;

std::vector<std::uint8_t> ClientMatch::hello(const Token& token) const {
  Hello h;
  h.token = token;
  return encode(h);
}

void ClientMatch::on_message(bool reliable, std::span<const std::uint8_t> data) {
  auto type = message_type(data);
  if (!type) return;
  if (*type == MsgType::Welcome && reliable && state_ == State::Joining) return welcome(data);
  if (*type == MsgType::Refused && reliable && state_ == State::Joining) {
    refused_ = decode_refused(data);
    state_ = State::Refused;
    return;
  }
  if (*type == MsgType::Update && !reliable && state_ == State::Playing) return update(data);
}

void ClientMatch::welcome(std::span<const std::uint8_t> data) {
  auto w = decode_welcome(data);
  if (!w || w->version != kProtocolVersion || w->level_hash != level_hash(level_)) {
    state_ = State::Failed;
    return;
  }
  seat_ = w->seat;
  seats_ = w->seats;
  rows_.assign(seats_, SeatScore{});
  steps_per_update_ = w->steps_per_update;
  world_ = std::make_unique<World>(level_, seats_);
  for (std::size_t s = 0; s < seats_; ++s)
    if (s != seat_) world_->set_active(s, false);
  prev_own_ = world_->player(seat_);
  // A first guess; the server's input_lead corrects it within a few updates.
  next_step_ = w->next_step + static_cast<std::uint32_t>(config_.target_lead) + 2;
  state_ = State::Playing;
}

const ClientMatch::Predicted* ClientMatch::find(std::uint32_t step) const {
  const Predicted& p = predicted_[step % predicted_.size()];
  return p.valid && p.step == step ? &p : nullptr;
}

std::optional<PlayerState> ClientMatch::predicted(std::uint32_t step) const {
  const Predicted* p = find(step);
  if (!p) return std::nullopt;
  return player_from_own(p->after, p->input.yaw, p->input.pitch);
}

double ClientMatch::step_fraction() const { return std::clamp(step_accum_ / kStepMicros, 0.0, 1.0); }

const PlayerState& ClientMatch::own() const {
  static const PlayerState none;
  return world_ ? world_->player(seat_) : none;
}

void ClientMatch::place_others(const net::Snapshot& others) {
  std::vector<bool> seen(seats_, false);
  for (const auto& e : others) {
    const std::size_t s = e.id - 1u;
    if (s >= seats_ || s == seat_) continue;
    seen[s] = true;
    if (!world_->player(s).active) world_->set_active(s, true);
    world_->set_player(s, player_from_entity(e), false);
  }
  for (std::size_t s = 0; s < seats_; ++s)
    if (s != seat_ && !seen[s] && world_->player(s).active) world_->set_active(s, false);
}

void ClientMatch::update(std::span<const std::uint8_t> data) {
  auto head = peek_update(data);
  if (!head) {
    ++stats_.updates_undecodable;
    return;
  }
  if (head->seq <= newest_seq_) {
    ++stats_.updates_stale;
    return;
  }
  const net::Snapshot* baseline = nullptr;
  if (head->baseline_seq) {
    auto it = std::find_if(received_.begin(), received_.end(),
                           [&](const Received& r) { return r.seq == head->baseline_seq; });
    if (it == received_.end()) {
      ++stats_.updates_undecodable;
      return;
    }
    baseline = &it->others;
  }
  auto m = decode_update(data, baseline);
  if (!m) {
    ++stats_.updates_undecodable;
    return;
  }
  ++stats_.updates;
  stats_.update_bytes += data.size();
  newest_seq_ = m->seq;
  newest_step_ = m->last_step;
  // -128: the server has no input from us yet. A lead about inputs labelled
  // before the last clock jump says nothing about the clock as it is now.
  const std::uint32_t newest_input = m->last_step + 1 + static_cast<std::uint32_t>(static_cast<std::int32_t>(m->input_lead));
  if (m->input_lead != -128 && (!jumped_ || static_cast<std::int32_t>(newest_input - jump_step_) >= 0)) {
    last_lead_ = m->input_lead;
    have_lead_ = true;
  }
  equipment_ = m->equipment;
  pickup_ = m->pickup;
  received_.push_back({m->seq, m->last_step, m->others, std::move(m->bolts)});
  while (received_.size() > kReceivedKept) received_.pop_front();
  if (!render_started_) {
    render_step_ = newest_step_ - config_.interp_delay_steps;
    render_started_ = true;
  }
  place_others(m->others);
  health_ = m->health;
  respawn_in_ = m->respawn_in;
  if (m->health == 0) {
    down_ = true;
  } else if (down_) {
    down_ = false;
    respawned_ = true;
    ++stats_.respawns;
  }
  for (const auto& shot : m->shots)
    if (shot.shooter != seat_ && shots_.size() < 256) shots_.push_back(shot);
  for (std::size_t i = 0; i < m->events.size(); ++i) {
    const auto id = static_cast<std::uint16_t>(m->first_event_id + i);
    if (static_cast<std::int16_t>(static_cast<std::uint16_t>(id - next_event_id_)) < 0) {
      ++stats_.events_repeated;
      continue;
    }
    next_event_id_ = static_cast<std::uint16_t>(id + 1);
    ++stats_.events;
    if (events_.size() < 256) events_.push_back(m->events[i]);
  }
  if (m->match) {
    phase_ = m->match->phase;
    phase_end_ = m->match->phase_end;
    score_limit_ = m->match->score_limit;
    single_ = m->match->single;
    for (const auto& [seat, row] : m->match->rows)
      if (seat < rows_.size()) rows_[seat] = row;
  }
  if (m->has_own) reconcile(*m);
}

std::vector<ShotEvent> ClientMatch::take_shots() { return std::exchange(shots_, {}); }
std::vector<GameEvent> ClientMatch::take_events() { return std::exchange(events_, {}); }

void ClientMatch::reconcile(const UpdateMsg& m) {
  const std::uint32_t s = m.last_step;
  const Predicted* p = find(s);
  const bool respawn = std::exchange(respawned_, false);  // a new place, not a misprediction
  if (p && p->after == m.own && !force_replay_) return;  // the prediction was right
  force_replay_ = false;
  if (!respawn && p) {
    ++stats_.corrections;
    stats_.correction_distance_sum += distance(p->after, m.own);
  }
  // Put the player where the server says, then replay the inputs after it.
  const PlayerState& cur = world_->player(seat_);
  world_->set_player(seat_, player_from_own(m.own, cur.yaw, cur.pitch));
  for (std::uint32_t k = s + 1; static_cast<std::int32_t>(next_step_ - k) > 0; ++k) {
    Predicted& q = slot(k);
    if (!q.valid || q.step != k) break;
    world_->step_player(seat_, q.input);
    q.after = own_state(world_->player(seat_));
    ++stats_.replayed_steps;
  }
}

std::vector<std::uint8_t> ClientMatch::inputs_message() const {
  InputsMsg m;
  m.ack = newest_seq_;
  const std::uint32_t last = next_step_ - 1;
  std::uint32_t first = last;
  for (std::uint32_t k = 1; k < kInputRedundancy && find(last - k); ++k) first = last - k;
  m.first_step = first;
  for (std::uint32_t k = first; k != next_step_; ++k) m.inputs.push_back(find(k)->input);
  return encode(m);
}

std::vector<std::vector<std::uint8_t>> ClientMatch::advance(Micros now, const Sampler& sample) {
  std::vector<std::vector<std::uint8_t>> out;
  if (state_ != State::Playing) return out;
  if (!clock_started_) {
    clock_started_ = true;
    last_now_ = now;
  }
  const double dt = static_cast<double>(std::max<Micros>(0, now - last_now_));
  last_now_ = now;

  // Keep the newest input arriving target_lead steps early.
  if (have_lead_) {
    const std::int32_t err = last_lead_ - config_.target_lead;  // > 0: too far ahead
    if (err > kJumpIfOffBy || err < -kJumpIfOffBy) {
      next_step_ = static_cast<std::uint32_t>(static_cast<std::int64_t>(next_step_) - err);
      ++stats_.clock_jumps;
      force_replay_ = true;
      jumped_ = true;
      jump_step_ = next_step_;
      // Inputs at or after the new next step were never used; replaying from
      // the server's state will use what is kept for the steps before it.
      for (auto& q : predicted_)
        if (q.valid && static_cast<std::int32_t>(q.step - next_step_) >= 0) q.valid = false;
    }
    rate_ = err > 0 ? 0.97 : err < 0 ? 1.03 : 1.0;
    have_lead_ = false;
  }
  step_accum_ += dt * rate_;
  int steps = 0;
  while (step_accum_ >= kStepMicros && steps < kMaxStepsPerAdvance) {
    step_accum_ -= kStepMicros;
    ++steps;
    Input in = sample(world_->player(seat_));
    if (in.held(kFire)) {
      // How far behind this input's step the others on screen are.
      const double behind = (static_cast<double>(next_step_) - render_step_) * kViewDelayPerStep;
      in.view_delay = static_cast<std::uint8_t>(std::clamp<long>(std::lround(behind), 0, 255));
    } else {
      in.view_delay = 0;
    }
    prev_own_ = world_->player(seat_);
    if (!down_) world_->step_player(seat_, in);
    Predicted& q = slot(next_step_);
    q = {next_step_, in, own_state(world_->player(seat_)), true};
    ++next_step_;
    ++stats_.steps_predicted;
    auto msg = inputs_message();
    stats_.input_bytes += msg.size();
    out.push_back(std::move(msg));
  }
  if (step_accum_ >= kStepMicros) step_accum_ = 0;  // too far behind: drop the backlog

  // The render clock for other players runs at real time, pulled gently
  // towards interp_delay behind the newest update.
  if (render_started_) {
    render_step_ += dt / kStepMicros;
    const double target = newest_step_ - config_.interp_delay_steps;
    const double err = target - render_step_;
    if (std::fabs(err) > 12) render_step_ = target;
    else render_step_ += err * 0.05;
  }
  return out;
}

std::vector<Bolt> ClientMatch::bolts() const {
  if (received_.empty() || phase_ == MatchPhase::Ended) return {};
  const Received* a = &received_.front();
  for (const auto& b : received_) {
    if (b.last_step <= render_step_) {
      a = &b;
      continue;
    }
    if (a == &b) break;
    auto out = a->bolts;
    const double t = (render_step_ - a->last_step) / (b.last_step - a->last_step);
    for (auto& bolt : out)
      for (const auto& next : b.bolts)
        if (next.id == bolt.id) {
          for (int i = 0; i < 3; ++i)
            bolt.pos[i] += static_cast<float>(t * (next.pos[i] - bolt.pos[i]));
          break;
        }
    return out;
  }
  return a->bolts;
}

std::optional<PlayerState> ClientMatch::other(std::size_t seat) const {
  if (seat >= seats_ || seat == seat_ || received_.empty()) return std::nullopt;
  const auto id = static_cast<std::uint16_t>(seat + 1);
  auto entity_in = [&](const Received& r) -> const net::Entity* {
    for (const auto& e : r.others)
      if (e.id == id) return &e;
    return nullptr;
  };
  // The newest update at or before the render step, and the one after it.
  const Received* a = nullptr;
  const Received* b = nullptr;
  for (const auto& r : received_) {
    if (r.last_step <= render_step_) a = &r;
    else if (!b) b = &r;
  }
  const net::Entity* ea = a ? entity_in(*a) : nullptr;
  const net::Entity* eb = b ? entity_in(*b) : nullptr;
  if (!ea && !eb) return std::nullopt;
  if (!ea) return player_from_entity(*eb);
  if (!eb) return player_from_entity(*ea);
  const double t = std::clamp((render_step_ - a->last_step) / static_cast<double>(b->last_step - a->last_step), 0.0, 1.0);
  PlayerState pa = player_from_entity(*ea), pb = player_from_entity(*eb), p = pa;
  for (int i = 0; i < 3; ++i) p.pos[i] = static_cast<float>(pa.pos[i] + (pb.pos[i] - pa.pos[i]) * t);
  p.yaw = lerp_yaw(pa.yaw, pb.yaw, t);
  p.pitch = static_cast<std::int16_t>(std::lround(pa.pitch + (pb.pitch - pa.pitch) * t));
  p.on_ground = t < 0.5 ? pa.on_ground : pb.on_ground;
  p.boosting = t < 0.5 ? pa.boosting : pb.boosting;
  return p;
}

}  // namespace cosmic_frontier
