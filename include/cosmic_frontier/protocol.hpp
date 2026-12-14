#pragma once

// The game's messages over netplay-kit's transport (docs/design.md, "Network
// protocol"). Every message starts with a type byte. Decoders check sizes and
// ranges and return nothing for anything malformed.
//
//   Hello    client -> server, reliable:   version, match token
//   Welcome  server -> client, reliable:   version, seat, seats, level hash,
//                                          the next step, steps per update
//   Refused  server -> client, reliable:   why
//   Inputs   client -> server, unreliable: newest update received, and the
//                                          inputs for the last few steps
//   Update   server -> client, unreliable: the world after a step, made for
//                                          this client: its own player in full
//                                          precision and health, the others
//                                          delta-coded, the shots fired since
//                                          the last update (sent once), and the
//                                          hits and kills this client has not
//                                          confirmed yet (repeated until it has),
//                                          and the match's phase and the score
//                                          rows that changed since the last
//                                          update it confirmed

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "cosmic_frontier/combat.hpp"
#include "cosmic_frontier/input.hpp"
#include "cosmic_frontier/net/delta.hpp"
#include "cosmic_frontier/world.hpp"

namespace cosmic_frontier {

inline constexpr std::uint16_t kProtocolVersion = 7;
inline constexpr std::size_t kTokenBytes = 32;
inline constexpr std::size_t kMaxInputsPerPacket = 8;
inline constexpr std::size_t kInputRedundancy = 3;  // inputs a client sends each step (this one and two before)

using Token = std::array<std::uint8_t, kTokenBytes>;

// The match token as written in CF_MATCH_TOKEN and typed by players: either
// 32 hex digits (16 bytes; the rest of the token is zero) or 43 characters of
// unpadded base64url (32 bytes, the form the deploy host generates). Nothing
// for anything else.
std::optional<Token> parse_token(std::string_view text);

enum class MsgType : std::uint8_t { Hello = 1, Welcome = 2, Refused = 3, Inputs = 4, Update = 5 };
enum class RefuseReason : std::uint8_t { Version = 1, Token = 2, Full = 3 };

struct Hello {
  std::uint16_t version = kProtocolVersion;
  Token token{};
};

struct Welcome {
  std::uint16_t version = kProtocolVersion;
  std::uint8_t seat = 0;
  std::uint8_t seats = 0;
  std::uint64_t level_hash = 0;
  std::uint32_t next_step = 0;  // the server's next step when this was sent
  std::uint8_t steps_per_update = 2;
};

struct InputsMsg {
  std::uint32_t ack = 0;         // newest update sequence decoded; 0: none yet
  std::uint32_t first_step = 0;  // the step of inputs[0]
  std::vector<Input> inputs;     // 1..kMaxInputsPerPacket, consecutive steps
};

// The client's own player, at full network precision.
struct OwnState {
  std::int32_t pos[3] = {};  // units of kPositionQuantum
  std::int32_t vel[3] = {};  // units of kVelocityQuantum
  bool on_ground = false;
  std::uint8_t fuel = 0;     // boost left, in steps (0..kBoostFuelSteps)

  friend bool operator==(const OwnState&, const OwnState&) = default;
};

// A shot someone else fired: who, and where its line ended (a wall, a player
// or its range), to 1/64 m. Cosmetic: sent once.
struct ShotEvent {
  std::uint8_t shooter = 0;  // seat
  std::array<float, 3> end{};

  friend bool operator==(const ShotEvent&, const ShotEvent&) = default;
};

// What the server decided. A hit goes to the shooter (a hit marker) and the
// victim; a kill goes to everyone.
enum class EventType : std::uint8_t { Hit = 0, Kill = 1 };
struct GameEvent {
  EventType type = EventType::Hit;
  std::uint8_t shooter = 0;  // seat; for a kill, the killer
  std::uint8_t victim = 0;   // seat
  std::uint8_t damage = 0;   // hits only
  bool head = false;

  friend bool operator==(const GameEvent&, const GameEvent&) = default;
};

// The match (docs/design.md, decision 3): free-for-all, first to the score
// limit or most take-downs when time runs out.
//   Waiting: fewer than two players; take-downs are not counted.
//   Playing: until someone reaches the score limit or the time runs out.
//   Ended:   the end screen; no one can fire; then the next match.
enum class MatchPhase : std::uint8_t { Waiting = 0, Playing = 1, Ended = 2 };

// One seat's row on the scoreboard.
struct SeatScore {
  bool present = false;  // someone sits there
  bool bot = false;      // a bot the server plays
  std::uint8_t kills = 0;
  std::uint8_t deaths = 0;

  friend bool operator==(const SeatScore&, const SeatScore&) = default;
};

// The seats in the order of the scoreboard: most take-downs first, then
// fewest times taken down, then by seat. Empty seats are left out.
std::vector<std::size_t> standings(const std::vector<SeatScore>& rows);
// The winners: the first in the standings and everyone level with them
// (as many take-downs and as few times down).
std::vector<std::size_t> winners(const std::vector<SeatScore>& rows);

// The match's state, and the rows that changed since what the client
// confirmed: rows carry their whole new value, so a repeat does no harm.
struct MatchInfo {
  MatchPhase phase = MatchPhase::Waiting;
  std::uint32_t phase_end = 0;   // Playing: the step the time runs out; Ended: the next match begins
  std::uint8_t score_limit = 0;  // 0: none
  bool single = false;           // one match through the lobby: after the end screen, back to the lobby
  std::vector<std::pair<std::uint8_t, SeatScore>> rows;  // (seat, row)

  friend bool operator==(const MatchInfo&, const MatchInfo&) = default;
};

inline constexpr std::size_t kMaxShotsPerUpdate = 64;
inline constexpr std::size_t kMaxEventsPerUpdate = 32;

struct Bolt {
  std::uint8_t shooter = 0;
  std::uint16_t id = 0;
  std::array<float, 3> pos{};
  friend bool operator==(const Bolt&, const Bolt&) = default;
};
inline constexpr unsigned kMaxBolts = kMaxPlayers * ((kPlasmaLife + kPlasmaCooldownSteps - 1) / kPlasmaCooldownSteps);

struct UpdateMsg {
  std::uint32_t seq = 0;            // 1, 2, ... for this client
  std::uint32_t baseline_seq = 0;   // what `others` is coded against; 0: none
  std::uint32_t last_step = 0;      // the step this is the world after
  std::int8_t input_lead = 0;       // newest input step from this client minus the server's next step; -128: none yet
  bool has_own = false;             // false while this client's player is down
  OwnState own;
  std::uint8_t health = kMaxHealth; // 0: down
  std::uint8_t respawn_in = 0;      // steps until back, while down
  net::Snapshot others;             // decoded: the full snapshot
  std::vector<ShotEvent> shots;
  std::uint8_t equipment = slot_bit(Slot::Rifle);
  bool pickup = false;
  std::vector<Bolt> bolts;
  std::uint16_t first_event_id = 0; // the id of events[0]; the rest follow in order
  std::vector<GameEvent> events;
  std::optional<MatchInfo> match;   // only when something changed since the client's confirmed update
};

// Players other than the receiver, as snapshot entities (id = seat + 1).
// Position in 1/64 m (18 bits each, so within 2 km of the origin), yaw and
// pitch to 8 bits, on-ground.
const net::Schema& player_schema();
net::Entity player_entity(std::size_t seat, const PlayerState& p);
PlayerState player_from_entity(const net::Entity& e);  // with zero velocity

OwnState own_state(const PlayerState& p);
PlayerState player_from_own(const OwnState& o, std::uint16_t yaw, std::int16_t pitch);

std::optional<MsgType> message_type(std::span<const std::uint8_t> msg);

std::vector<std::uint8_t> encode(const Hello& m);
std::optional<Hello> decode_hello(std::span<const std::uint8_t> msg);
std::vector<std::uint8_t> encode(const Welcome& m);
std::optional<Welcome> decode_welcome(std::span<const std::uint8_t> msg);
std::vector<std::uint8_t> encode_refused(RefuseReason why);
std::optional<RefuseReason> decode_refused(std::span<const std::uint8_t> msg);
std::vector<std::uint8_t> encode(const InputsMsg& m);
std::optional<InputsMsg> decode_inputs(std::span<const std::uint8_t> msg);

// `baseline` must be the snapshot of update baseline_seq (null when 0).
std::vector<std::uint8_t> encode(const UpdateMsg& m, const net::Snapshot* baseline);
// The update's header only, so the receiver can find the baseline it needs.
std::optional<UpdateMsg> peek_update(std::span<const std::uint8_t> msg);
std::optional<UpdateMsg> decode_update(std::span<const std::uint8_t> msg, const net::Snapshot* baseline);

}  // namespace cosmic_frontier
