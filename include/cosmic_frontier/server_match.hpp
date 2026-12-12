#pragma once

// The server's side of one match, without a network of its own (docs/
// design.md, point 1): whoever hosts it passes in what connections send and
// sends what it gives back. It owns the World, seats players who present the
// match token, takes their inputs, steps 60 times a second and makes each
// client's update every `steps_per_update` steps.
//
// Inputs: a client labels each input with the step it is for and sends the
// last few every step. The server keeps those for the next 64 steps; at step
// S it uses the input for S, or repeats the player's last one if it never
// came. Inputs for steps already done are dropped.
//
// Shooting (combat.hpp): before each step, every player who holds fire and
// whose rifle is ready fires from their eye along their aim. The line stops
// at the level as it is now and is tested against the other players where
// they were on the shooter's screen: the input says how far back that was,
// and the server keeps where everyone was for the last 32 steps, rewinding
// at most kRewindLimitSteps. All shots of a step are judged before any
// damage is applied, so two players can take each other down at once. A
// player taken down leaves the world and comes back after kRespawnSteps at
// the spawn point farthest from everyone else.

#include <array>
#include <deque>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "cosmic_frontier/level.hpp"
#include "cosmic_frontier/protocol.hpp"
#include "cosmic_frontier/world.hpp"

namespace cosmic_frontier {

using ConnId = std::uint32_t;

struct ServerMatchConfig {
  std::size_t seats = 8;
  Token token{};
  std::uint8_t steps_per_update = 2;   // 60 steps a second, 30 updates (decision 9)
  std::uint32_t input_window = 64;     // steps ahead an input may be for
  std::uint32_t malformed_limit = 50;  // bad messages before a client is dropped
  // Off only to measure the worst case (cf_loadtest --no-damage): shots are
  // fired, judged and sent as usual, but nobody goes down, so everyone stays
  // in the world and in every update.
  bool damage = true;
};

struct ServerMatchStats {
  std::uint64_t updates_sent = 0;
  std::uint64_t update_bytes = 0;     // game payload, server to clients
  std::uint64_t input_messages = 0;
  std::uint64_t input_bytes = 0;      // game payload, clients to server
  std::uint64_t inputs_used = 0;      // player-steps with their own input
  std::uint64_t inputs_missing = 0;   // player-steps that repeated the last input
  std::uint64_t inputs_late = 0;      // for a step already done (mostly the redundant copies)
  std::uint64_t inputs_far = 0;       // too far ahead
  std::uint64_t malformed = 0;
  std::uint64_t refused = 0;
  std::uint64_t dropped = 0;          // clients disconnected for bad messages
  std::uint64_t shots = 0;
  std::uint64_t hits = 0;
  std::uint64_t head_hits = 0;
  std::uint64_t kills = 0;
  std::uint64_t rewound_steps = 0;    // summed over shots: how far back they were judged
};

struct Outgoing {
  ConnId conn = 0;
  bool reliable = false;
  std::vector<std::uint8_t> data;
};

class ServerMatch {
 public:
  ServerMatch(const Level& level, const ServerMatchConfig& config);
  ~ServerMatch();

  void on_message(ConnId conn, bool reliable, std::span<const std::uint8_t> data);
  void on_disconnect(ConnId conn);

  // One simulation step, then updates if one is due.
  void step();

  // What to send, and connections to close (malformed traffic).
  std::vector<Outgoing> take_outgoing();
  std::vector<ConnId> take_disconnects();

  const World& world() const { return world_; }
  std::size_t players() const;
  int health(std::size_t seat) const { return health_.at(seat); }
  const ServerMatchStats& stats() const { return stats_; }

 private:
  struct Client;
  Client* find(ConnId conn);
  void hello(ConnId conn, std::span<const std::uint8_t> data);
  void inputs(Client& c, std::span<const std::uint8_t> data);
  void bad(ConnId conn);
  void send_updates();
  void fire(const std::vector<Input>& inputs, std::uint32_t now);
  void respawns(std::uint32_t next);
  void record_history(std::uint32_t step);
  void place_at_spawn(std::size_t seat);
  void broadcast(const GameEvent& e);
  void queue_event(Client& c, const GameEvent& e);
  Client* client_at(std::size_t seat);

  struct Past {  // everyone's feet after one step
    std::uint32_t step = 0;
    bool valid = false;
    std::vector<std::array<float, 3>> feet;
    std::vector<bool> present;
  };

  ServerMatchConfig config_;
  Level level_;
  std::uint64_t level_hash_;
  World world_;
  std::vector<std::unique_ptr<Client>> clients_;
  std::vector<Input> last_input_;  // per seat
  std::vector<int> health_;                   // per seat
  std::vector<std::uint32_t> respawn_step_;   // per seat, while down
  std::vector<std::uint32_t> next_fire_;      // per seat: the first step the rifle is ready
  std::array<Past, 32> past_;
  std::vector<Outgoing> outgoing_;
  std::vector<ConnId> disconnects_;
  std::vector<std::uint32_t> strikes_conn_, strikes_count_;  // malformed counts for unseated connections
  ServerMatchStats stats_;
};

}  // namespace cosmic_frontier
