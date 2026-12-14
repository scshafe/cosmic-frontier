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
//
// The match (decision 3, MatchPhase in protocol.hpp): with fewer than two
// players it waits and take-downs are not counted. With two or more a match
// begins: each take-down is a point, and the first to `score_limit`, or the
// most when `time_limit_steps` run out, wins (ties: fewer times taken down,
// then a shared win). Then the end screen for `end_steps`: everyone leaves
// the world, no one fires, and the next match begins with everyone back at
// the spawn points and the scores at zero. Below two players it waits again.
// A seat's score belongs to whoever sits there: a player who leaves takes
// their score with them, and a newcomer starts at zero.
//
// Bots (`fill`): while at least one person plays, the server fills the match
// with bots up to `fill` players, playing them itself with the same brain as
// cf_bot (bot.hpp), seeing everyone where they are now. A person who joins
// takes a bot's seat when the match is full; the bots leave when the last
// person does.
//
// Through the lobby (`single_match`, cf_gameserver): the lobby gives each
// person a seat (the first `reserved` seats), and netplay-kit's game server
// checks their token and calls assign(); the bots, if any, sit in the rest
// from the start. One match: it begins when every person has arrived (or
// `start_wait_steps` after the first did), plays to the end screen, and then
// the match is finished(). A person who drops keeps their seat and score and
// may come back. No one arriving is a no-show; everyone gone for
// `abandon_steps` after someone came, abandoned.

#include <array>
#include <deque>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "cosmic_frontier/bot.hpp"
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
  std::uint8_t score_limit = 15;                             // take-downs to win; 0: none
  std::uint32_t time_limit_steps = 10 * 60 * kStepsPerSecond; // 10 minutes; 0: none
  std::uint32_t end_steps = 15 * kStepsPerSecond;           // the end screen
  std::size_t fill = 0;                                     // bots fill the match up to this many players
  std::uint64_t bot_seed = 1;
  // Through the lobby:
  std::size_t reserved = 0;          // seats given only by assign(), never to bots
  bool single_match = false;
  std::uint32_t start_wait_steps = 20 * kStepsPerSecond;
  std::uint32_t no_show_steps = 60 * kStepsPerSecond;
  std::uint32_t abandon_steps = 30 * kStepsPerSecond;
};

// How a single match ended.
enum class MatchEnd : std::uint8_t { None, Completed, Abandoned, NoShow };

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
  std::uint64_t plasma_shots = 0;
  std::uint64_t hits = 0;
  std::uint64_t head_hits = 0;
  std::uint64_t kills = 0;
  std::uint64_t rewound_steps = 0;    // summed over shots: how far back they were judged
  std::uint64_t matches_begun = 0;
  std::uint64_t matches_ended = 0;
  std::uint64_t bots_added = 0;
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
  // The connection proved it holds `seat` (the lobby's token, checked by the
  // game server): its Hello takes that seat, whatever token it carries.
  void assign(ConnId conn, std::size_t seat);
  void on_disconnect(ConnId conn);

  // One simulation step, then updates if one is due.
  void step();

  // What to send, and connections to close (malformed traffic).
  std::vector<Outgoing> take_outgoing();
  std::vector<ConnId> take_disconnects();

  const World& world() const { return world_; }
  std::size_t players() const;  // people (connections) seated
  std::size_t bots() const;
  int health(std::size_t seat) const { return health_.at(seat); }
  bool is_bot(std::size_t seat) const { return occupant_.at(seat) == Occupant::Bot; }
  MatchPhase phase() const { return phase_; }
  std::uint32_t phase_end() const { return phase_end_; }
  const SeatScore& score(std::size_t seat) const { return rows_.at(seat); }
  const std::vector<SeatScore>& scores() const { return rows_; }
  // A single match that is over (the end screen shown, or no one came, or
  // everyone left): the host may let go.
  bool finished() const { return end_ != MatchEnd::None; }
  MatchEnd end() const { return end_; }
  bool seat_ever_joined(std::size_t seat) const { return joined_.at(seat); }
  const ServerMatchStats& stats() const { return stats_; }

 private:
  struct Client;
  Client* find(ConnId conn);
  void hello(ConnId conn, std::span<const std::uint8_t> data);
  void inputs(Client& c, std::span<const std::uint8_t> data);
  void bad(ConnId conn);
  void send_updates();
  void fire(const std::vector<Input>& inputs, std::uint32_t now);
  void collect();
  void respawns(std::uint32_t next);
  void record_history(std::uint32_t step);
  void place_at_spawn(std::size_t seat);
  void broadcast(const GameEvent& e);
  void queue_event(Client& c, const GameEvent& e);
  Client* client_at(std::size_t seat);
  void manage_bots();
  void add_bot(std::size_t seat);
  void remove_bot(std::size_t seat);
  void seat_player(std::size_t seat);
  void free_seat(std::size_t seat);
  void update_phase(std::uint32_t next);
  void begin_match(std::uint32_t next);
  void end_match(std::uint32_t next);
  void wait_for_players();
  void bump_row(std::size_t seat);
  void bump_phase();
  std::size_t seated() const;

  enum class Occupant : std::uint8_t { Empty, Human, Bot };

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
  std::vector<std::uint32_t> next_fire_;      // shared cooldown across switches
  struct Flight {
    Bolt bolt;
    std::array<float, 3> direction;
    unsigned remaining = kPlasmaLife;
  };
  std::vector<Flight> flights_;
  std::uint16_t next_bolt_ = 0;
  unsigned pickup_wait_ = 0;
  std::vector<std::uint8_t> equipment_;
  std::vector<Slot> selected_;
  std::array<Past, 32> past_;
  std::vector<Occupant> occupant_;                 // per seat
  std::vector<std::unique_ptr<WanderBot>> brains_;  // per seat, for bots
  std::vector<SeatScore> rows_;                    // per seat
  MatchPhase phase_ = MatchPhase::Waiting;
  std::uint32_t phase_end_ = 0;
  // Versions: each change to the phase or a row takes the next number, and a
  // client is sent what is newer than the update it last confirmed.
  // version_ starts at 1 so a newcomer is always told the phase and limits.
  std::uint32_t version_ = 1;
  std::vector<std::uint32_t> row_version_;
  std::vector<std::pair<ConnId, std::size_t>> assigned_;  // connections given a seat, before their Hello
  std::vector<bool> joined_;                              // per seat: a person has sat there
  MatchEnd end_ = MatchEnd::None;
  std::optional<std::uint32_t> first_join_, nobody_since_;
  std::vector<Outgoing> outgoing_;
  std::vector<ConnId> disconnects_;
  std::vector<std::uint32_t> strikes_conn_, strikes_count_;  // malformed counts for unseated connections
  ServerMatchStats stats_;
};

}  // namespace cosmic_frontier
