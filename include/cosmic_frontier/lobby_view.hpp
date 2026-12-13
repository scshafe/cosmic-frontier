#pragma once

// What the app's lobby screens show and check, kept out of AppKit so it is
// tested on Linux (tests/lobby_view_test.cpp): the lobby's address as typed,
// the new-room form, and the text for the room list and a room's seats.

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "cosmic_frontier/lobby_client.hpp"

namespace cosmic_frontier {

inline constexpr std::string_view kLobbyGame = "cosmic-frontier";  // the lobby's game label for our rooms

// "cosmic-frontier.example.ts.net" -> "https://cosmic-frontier.example.ts.net".
// Accepts http:// or https://, a port, and a trailing '/'; refuses a path,
// spaces, or nothing. The result has no trailing '/'.
std::optional<std::string> lobby_base_url(std::string_view typed);

// A player's or a room's name as the lobby takes it: trimmed, 1 to `max`
// bytes, no control characters. Empty when it is not acceptable.
std::string clean_label(std::string_view typed, std::size_t max);
inline constexpr std::size_t kRoomNameMax = 40, kPlayerNameMax = 24;

struct NewRoomForm {  // as typed
  std::string name, people = "2", bots = "0", score_limit = "15", minutes = "10";
};
struct NewRoom {
  std::string name;
  int people = 2;
  RoomOptions options;
};
// The room to open, or what is wrong with the form, in words for the player.
std::variant<NewRoom, std::string> check_new_room(const NewRoomForm& form);

// The room list's columns: name, players ("1 of 4"), the match ("2 bots,
// first to 15, 10 min"), and the state in words.
std::array<std::string, 4> room_columns(const RoomInfo& room);
// Only our game's rooms, open ones first, then by name.
std::vector<RoomInfo> rooms_to_show(const std::vector<RoomInfo>& rooms);

// Inside a room: one line per seat ("1. Ana, ready", "2. (free)", "you" marked),
// then the bots and the limits.
std::vector<std::string> seat_lines(const RoomInfo& room, std::optional<std::size_t> mine);
// One line on what is happening, for the room screen.
std::string room_status(const LobbyClient& lobby);

}  // namespace cosmic_frontier
