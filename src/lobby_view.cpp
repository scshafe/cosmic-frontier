#include "cosmic_frontier/lobby_view.hpp"

#include <algorithm>
#include <charconv>

#include "cosmic_frontier/world.hpp"

namespace cosmic_frontier {
namespace {

std::string_view trim(std::string_view s) {
  while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\n' || s.front() == '\r'))
    s.remove_prefix(1);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\n' || s.back() == '\r'))
    s.remove_suffix(1);
  return s;
}

std::optional<long> whole_number(std::string_view s) {
  s = trim(s);
  long v = 0;
  const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
  if (s.empty() || r.ec != std::errc() || r.ptr != s.data() + s.size()) return std::nullopt;
  return v;
}

std::string limits_text(const RoomOptions& o) {
  std::string t;
  if (o.bots) t = std::to_string(o.bots) + (o.bots == 1 ? " bot, " : " bots, ");
  t += o.score_limit ? "first to " + std::to_string(o.score_limit) : "no score limit";
  if (o.time_limit_seconds) {
    const auto m = o.time_limit_seconds / 60, s = o.time_limit_seconds % 60;
    t += ", " + std::to_string(m) + " min";
    if (s) t += " " + std::to_string(s) + " s";
  } else {
    t += ", no time limit";
  }
  return t;
}

}  // namespace

std::optional<std::string> lobby_base_url(std::string_view typed) {
  std::string_view s = trim(typed);
  std::string scheme = "https://";
  if (s.substr(0, 8) == "https://") s.remove_prefix(8);
  else if (s.substr(0, 7) == "http://") {
    scheme = "http://";
    s.remove_prefix(7);
  }
  if (!s.empty() && s.back() == '/') s.remove_suffix(1);
  if (s.empty()) return std::nullopt;
  for (const char c : s) {
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' ||
                    c == '-' || c == ':' || c == '[' || c == ']';
    if (!ok) return std::nullopt;  // spaces, a path, a query
  }
  if (s.front() == '.' || s.front() == ':' || s.front() == '-') return std::nullopt;
  return scheme + std::string(s);
}

std::string clean_label(std::string_view typed, std::size_t max) {
  const std::string_view s = trim(typed);
  if (s.empty() || s.size() > max) return {};
  for (const char c : s) {
    const auto u = static_cast<unsigned char>(c);
    if (u < 0x20 || u == 0x7f) return {};
  }
  return std::string(s);
}

std::variant<NewRoom, std::string> check_new_room(const NewRoomForm& f) {
  NewRoom r;
  r.name = clean_label(f.name, kRoomNameMax);
  if (r.name.empty()) return std::string("Give the room a name (up to 40 letters).");
  const auto people = whole_number(f.people);
  const auto max = static_cast<long>(kMaxPlayers);
  if (!people || *people < 1 || *people > max) return std::string("People: a number from 1 to 64.");
  const auto bots = whole_number(f.bots.empty() ? "0" : f.bots);
  if (!bots || *bots < 0 || *bots > max - 1) return std::string("Bots: a number from 0 to 63.");
  if (*people + *bots > max) return std::string("People and bots together: at most 64.");
  const auto score = whole_number(f.score_limit.empty() ? "0" : f.score_limit);
  if (!score || *score < 0 || *score > 255) return std::string("Take-downs to win: 0 (none) to 255.");
  const auto minutes = whole_number(f.minutes.empty() ? "0" : f.minutes);
  if (!minutes || *minutes < 0 || *minutes > 60) return std::string("Minutes: 0 (none) to 60.");
  if (*score == 0 && *minutes == 0) return std::string("Set a score limit or a time limit, or the match never ends.");
  r.people = static_cast<int>(*people);
  r.options.bots = static_cast<std::size_t>(*bots);
  r.options.score_limit = static_cast<std::uint8_t>(*score);
  r.options.time_limit_seconds = static_cast<std::uint32_t>(*minutes * 60);
  return r;
}

std::array<std::string, 4> room_columns(const RoomInfo& room) {
  std::string state = room.state == "open"       ? (room.taken < room.seat_count ? "Open" : "Full")
                      : room.state == "starting" ? "Starting"
                      : room.state == "playing"  ? "Playing"
                      : room.state == "finished" ? "Finished"
                                                 : room.state;
  if (room.state == "open" && !room.error.empty()) state = "Open (could not start)";
  return {room.name, std::to_string(room.taken) + " of " + std::to_string(room.seat_count), limits_text(room.options),
          state};
}

std::vector<RoomInfo> rooms_to_show(const std::vector<RoomInfo>& rooms) {
  std::vector<RoomInfo> out;
  for (const RoomInfo& r : rooms)
    if (r.game == kLobbyGame) out.push_back(r);
  std::stable_sort(out.begin(), out.end(), [](const RoomInfo& a, const RoomInfo& b) {
    const bool ao = a.state == "open", bo = b.state == "open";
    if (ao != bo) return ao;
    return a.name < b.name;
  });
  return out;
}

std::vector<std::string> seat_lines(const RoomInfo& room, std::optional<std::size_t> mine) {
  std::vector<std::string> lines;
  for (std::size_t i = 0; i < room.seats.size(); ++i) {
    const auto& s = room.seats[i];
    std::string line = std::to_string(i + 1) + ". ";
    if (s.name.empty()) {
      line += "(free)";
    } else {
      line += s.name;
      if (mine && *mine == i) line += " (you)";
      line += s.ready ? ", ready" : ", not ready";
    }
    lines.push_back(line);
  }
  lines.push_back(limits_text(room.options));
  return lines;
}

std::string room_status(const LobbyClient& lobby) {
  using Stage = LobbyClient::Stage;
  switch (lobby.stage()) {
    case Stage::Outside:
      return lobby.error().empty() ? "" : lobby.error();
    case Stage::Joining:
      return "Taking a seat...";
    case Stage::InRoom: {
      const RoomInfo& r = lobby.room();
      std::size_t taken = 0, ready = 0;
      for (const auto& s : r.seats) {
        taken += !s.name.empty();
        ready += !s.name.empty() && s.ready;
      }
      if (r.error == "no_server") return "No game server could take the match; say ready again to retry.";
      if (r.state == "starting") return "Starting the match...";
      if (taken < r.seats.size())
        return "Waiting for players: " + std::to_string(taken) + " of " + std::to_string(r.seats.size()) +
               " seats taken.";
      return "Waiting for everyone to say ready: " + std::to_string(ready) + " of " + std::to_string(taken) + ".";
    }
    case Stage::Starting:
      return "Starting the match...";
    case Stage::Play:
      return "Joining the match...";
    case Stage::Failed:
      return lobby.error();
  }
  return {};
}

}  // namespace cosmic_frontier
