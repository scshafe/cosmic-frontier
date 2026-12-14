#pragma once

// The client's side of one match, without a network of its own (docs/
// design.md, point 2). The host passes in messages from the server and the
// time; the client match decides when the player's next input is due, asks
// for it, predicts the player's own movement at once, and gives back the
// packets to send.
//
// - Prediction and reconciliation: every input and the predicted state after
//   it are kept. An update says where the server had this player after step
//   S; if that differs from the prediction for S, the player is put where the
//   server says and the inputs after S are replayed.
// - Timing: the client labels inputs a little ahead of the server's clock so
//   they arrive just before they are needed. Each update says how far ahead
//   this client's newest input was (input_lead); the client runs its step
//   clock a few percent faster or slower to keep that near target_lead, and
//   jumps when it is far off.
// - Other players are drawn interp_delay steps in the past, between the two
//   updates around that time. A fire input says how far back that was
//   (Input::view_delay), so the server judges the shot against what was on
//   this screen.
// - While this client's player is down, its own player does not move; the
//   first update after the respawn puts it where the server placed it.
// - Shots, hits and kills arrive in updates; take_shots() and take_events()
//   hand each one over once.

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "cosmic_frontier/level.hpp"
#include "cosmic_frontier/protocol.hpp"
#include "cosmic_frontier/world.hpp"

namespace cosmic_frontier {

using Micros = std::int64_t;

struct ClientMatchConfig {
  std::int32_t target_lead = 2;        // steps an input should arrive before it is needed
  double interp_delay_steps = 4.0;     // other players are drawn this far behind the newest update
  std::size_t history = 256;           // predicted steps kept (over 4 seconds)
};

struct ClientMatchStats {
  std::uint64_t updates = 0;           // decoded and used
  std::uint64_t update_bytes = 0;      // game payload received
  std::uint64_t updates_stale = 0;     // older than one already used
  std::uint64_t updates_undecodable = 0;  // baseline unknown or malformed
  std::uint64_t input_bytes = 0;       // game payload sent
  std::uint64_t steps_predicted = 0;
  std::uint64_t corrections = 0;       // updates whose own state differed from the prediction
  std::uint64_t replayed_steps = 0;
  std::uint64_t clock_jumps = 0;
  double correction_distance_sum = 0;  // metres, over corrections
  std::uint64_t respawns = 0;          // back after being down (not counted as corrections)
  std::uint64_t events = 0;            // hits and kills handed over
  std::uint64_t events_repeated = 0;   // copies already seen
};

class ClientMatch {
 public:
  enum class State : std::uint8_t { Joining, Playing, Refused, Failed };

  explicit ClientMatch(const Level& level, const ClientMatchConfig& config = {});
  ~ClientMatch();

  // The first message to send, reliably, once connected.
  std::vector<std::uint8_t> hello(const Token& token) const;

  // A message from the server.
  void on_message(bool reliable, std::span<const std::uint8_t> data);

  // Moves the client's clock to `now`. For every step that became due, calls
  // sample(own predicted state) for the player's input, predicts it, and
  // returns an Inputs message to send unreliably.
  using Sampler = std::function<Input(const PlayerState& self)>;
  std::vector<std::vector<std::uint8_t>> advance(Micros now, const Sampler& sample);

  State state() const { return state_; }
  std::optional<RefuseReason> refused() const { return refused_; }
  std::size_t seat() const { return seat_; }
  std::size_t seats() const { return seats_; }

  // The player's own predicted state (after the newest input), the one
  // before it, and how far the clock is towards the next step (0..1): a
  // renderer draws the player between the two.
  const PlayerState& own() const;
  const PlayerState& own_previous() const { return prev_own_; }
  double step_fraction() const;
  // The predicted state after step `step`, if it is still kept.
  std::optional<PlayerState> predicted(std::uint32_t step) const;
  std::uint32_t next_step() const { return next_step_; }

  // Another player as drawn now (interpolated), if the client has seen it.
  std::optional<PlayerState> other(std::size_t seat) const;
  double render_step() const { return render_step_; }

  // Health from the newest update, and while down, steps until back.
  int health() const { return health_; }
  bool owns(Slot slot) const { return slot < Slot::Count && (equipment_ & slot_bit(slot)); }
  bool pickup() const { return pickup_; }
  std::vector<Bolt> bolts() const;
  bool down() const { return down_; }
  int respawn_in() const { return respawn_in_; }

  // The match as the server last said: its phase, the step that phase ends
  // at (0: no end), the score limit (0: none), and a row per seat. The step
  // the server is at, as far as this client knows: the newest update's.
  MatchPhase phase() const { return phase_; }
  std::uint32_t phase_end() const { return phase_end_; }
  int score_limit() const { return score_limit_; }
  bool single_match() const { return single_; }  // through the lobby: one match, then back to it
  const std::vector<SeatScore>& scores() const { return rows_; }
  std::uint32_t server_step() const { return newest_step_ + 1; }

  // Others' shots and the hits and kills received since the last call.
  std::vector<ShotEvent> take_shots();
  std::vector<GameEvent> take_events();

  // The client's world: the level, its own player and the others as last
  // placed. For a bot's eyes (lines of sight); null before joining.
  const World* world() const { return world_.get(); }

  const ClientMatchStats& stats() const { return stats_; }

 private:
  struct Predicted {
    std::uint32_t step = 0;
    Input input;
    OwnState after;
    bool valid = false;
  };
  struct Received {
    std::uint32_t seq = 0;
    std::uint32_t last_step = 0;
    net::Snapshot others;
    std::vector<Bolt> bolts;
  };

  void welcome(std::span<const std::uint8_t> data);
  void update(std::span<const std::uint8_t> data);
  void reconcile(const UpdateMsg& m);
  void place_others(const net::Snapshot& others);
  std::vector<std::uint8_t> inputs_message() const;
  Predicted& slot(std::uint32_t step) { return predicted_[step % predicted_.size()]; }
  const Predicted* find(std::uint32_t step) const;

  ClientMatchConfig config_;
  Level level_;
  std::unique_ptr<World> world_;
  State state_ = State::Joining;
  std::optional<RefuseReason> refused_;
  std::size_t seat_ = 0, seats_ = 0;
  std::uint8_t steps_per_update_ = 2;

  // step clock
  bool clock_started_ = false;
  Micros last_now_ = 0;
  double step_accum_ = 0;    // microseconds towards the next step
  double rate_ = 1.0;        // step clock speed
  std::uint32_t next_step_ = 0;
  std::int32_t last_lead_ = 0;
  bool have_lead_ = false;
  bool jumped_ = false;
  std::uint32_t jump_step_ = 0;  // the first step labelled after the last jump
  bool force_replay_ = false;  // after a clock jump the next update replays regardless

  PlayerState prev_own_;
  int health_ = kMaxHealth;
  std::uint8_t equipment_ = slot_bit(Slot::Rifle);
  bool pickup_ = false;
  bool down_ = false;
  bool respawned_ = false;  // the next own state is the respawn, not a misprediction
  int respawn_in_ = 0;
  std::uint16_t next_event_id_ = 0;
  MatchPhase phase_ = MatchPhase::Waiting;
  std::uint32_t phase_end_ = 0;
  int score_limit_ = 0;
  bool single_ = false;
  std::vector<SeatScore> rows_;
  std::vector<ShotEvent> shots_;
  std::vector<GameEvent> events_;
  std::vector<Predicted> predicted_;
  std::deque<Received> received_;   // newest last; baselines and interpolation
  std::uint32_t newest_seq_ = 0;
  std::uint32_t newest_step_ = 0;
  double render_step_ = 0;
  bool render_started_ = false;

  ClientMatchStats stats_;
};

}  // namespace cosmic_frontier
