#pragma once

// A match through netplay-kit's lobby (docs/design.md, milestone 5): the
// HostedMatch that netplay-kit's game server runs for each room. The game
// server holds the rooms, checks each player's token with its Join and posts
// the result to the lobby; this runs our ServerMatch for one room, in its
// single-match mode, on the game server's connections and clock.
//
// The room's seats are the people's. Its options (set by whoever opened the
// room, at most 1 KiB, public) may say:
//   {"bots": 0..63,          bots in seats of their own beside the people's (default 0)
//    "score_limit": 0..255,  take-downs to win (default 15; 0: none)
//    "time_limit": 0..3600}  seconds (default 600; 0: none)
// Anything else, or values out of range, and the room is refused (the lobby
// tells its opener). People plus bots: at most 64.
//
// The result posted to the lobby (result_json; the lobby shows it as the
// room's result.game) is
//   {"scores": [{"seat", "bot", "kills", "deaths"}...], "winners": [seat...]}
// for the seats that played, best first.

#include <memory>
#include <optional>
#include <string>

#include <npk/gameserver/hosted_match.hpp>

#include "cosmic_frontier/level.hpp"
#include "cosmic_frontier/lobby_client.hpp"
#include "cosmic_frontier/server_match.hpp"

namespace cosmic_frontier {

// Nothing for options this game cannot run with `people` seats.
std::optional<RoomOptions> parse_room_options(const npk::json::Value& options, std::size_t people);

class HostedMatch final : public npk::gameserver::HostedMatch {
 public:
  HostedMatch(npk::session::MatchIo& io, const Level& level, std::size_t people, const RoomOptions& options,
              std::uint64_t bot_seed = 1);

  bool add_player(npk::transport::ConnectionId id, std::size_t seat) override;
  bool seat_connected(std::size_t seat) const override;
  void remove_player(npk::transport::ConnectionId id) override;
  void on_message(npk::transport::ConnectionId id, const npk::transport::Message& m) override;
  void update(npk::transport::Micros now) override;
  std::optional<npk::transport::Micros> next_wake() const override;
  bool done() const override;
  End end() const override;
  std::uint64_t frames() const override;
  bool seat_joined(std::size_t seat) const override;
  std::string result_json() const override;

  const ServerMatch& match() const { return match_; }

 private:
  void flush();

  npk::session::MatchIo& io_;
  ServerMatch match_;
  std::size_t people_;
  std::vector<std::optional<npk::transport::ConnectionId>> seat_conn_;  // per people's seat
  bool started_ = false;
  npk::transport::Micros start_ = 0;
  std::uint64_t steps_done_ = 0;
};

// The factory for npk::gameserver::run: a HostedMatch per room, on `level`.
npk::gameserver::MatchFactory match_factory(const Level& level);

}  // namespace cosmic_frontier
