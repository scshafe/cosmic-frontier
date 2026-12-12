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

#include <array>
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
  const ServerMatchStats& stats() const { return stats_; }

 private:
  struct Client;
  Client* find(ConnId conn);
  void hello(ConnId conn, std::span<const std::uint8_t> data);
  void inputs(Client& c, std::span<const std::uint8_t> data);
  void bad(ConnId conn);
  void send_updates();

  ServerMatchConfig config_;
  Level level_;
  std::uint64_t level_hash_;
  World world_;
  std::vector<std::unique_ptr<Client>> clients_;
  std::vector<Input> last_input_;  // per seat
  std::vector<Outgoing> outgoing_;
  std::vector<ConnId> disconnects_;
  std::vector<std::uint32_t> strikes_conn_, strikes_count_;  // malformed counts for unseated connections
  ServerMatchStats stats_;
};

}  // namespace cosmic_frontier
