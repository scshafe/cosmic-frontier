#pragma once

// A player's side of netplay-kit's lobby (its include/npk/lobby/lobby.hpp has
// the whole API): list the rooms, open one, take a seat, say ready, wait for
// the match to start, and learn where to play (the game server's UDP address,
// the room and the seat's own token). Used by the macOS app and cf_bot.
//
// It does not do HTTP itself: the caller gives it a function that sends one
// request and calls back with the answer (the app over HTTPS with the system's
// URL loading, cf_bot and the tests over netplay-kit's plain-HTTP client).
// Callbacks must come on the thread that calls the LobbyClient, and may come
// after it is gone (they are then ignored).
//
// While in a room it keeps one long-poll open (GET the room, waiting up to 20
// s for a change), carrying the seat's secret: that is also how the lobby
// knows the player is still there (it frees a seat not heard from in 45 s).

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "cosmic_frontier/host.hpp"

namespace cosmic_frontier {

struct HttpCall {
  std::string method = "GET";
  std::string path;    // from the lobby's root: "/api/rooms"
  std::string body;    // JSON, or empty
  std::string bearer;  // a seat's secret, or empty
};
struct HttpReply {
  bool ok = false;    // an answer arrived (any status)
  int status = 0;
  std::string body;
  std::string error;  // when not ok
};
using HttpSend = std::function<void(const HttpCall&, std::function<void(const HttpReply&)>)>;

// What a room is set up with (its options, public): bots beside the people,
// take-downs to win (0: none) and minutes (0: none).
struct RoomOptions {
  std::size_t bots = 0;
  std::uint8_t score_limit = 15;
  std::uint32_t time_limit_seconds = 600;
};

struct RoomInfo {
  std::string id, name, game, state;  // state: open, starting, playing, finished
  int seat_count = 0, taken = 0;
  RoomOptions options;
  std::uint64_t version = 0;
  struct Seat {
    std::string name;  // empty: free
    bool ready = false;
  };
  std::vector<Seat> seats;  // in a room's own view only
  std::string error;        // e.g. "no_server": no game server could take it
};

// Where to play, once the room's match has started.
struct PlayInfo {
  std::string udp;  // the game server, "host:port"
  LobbySeat seat;   // the room and this seat's token
  std::size_t seat_index = 0;
};

class LobbyClient {
 public:
  enum class Stage : std::uint8_t {
    Outside,  // not in a room: listing them
    Joining,  // opening or joining a room
    InRoom,   // seated, waiting for everyone to be ready
    Starting, // the match has started: asking where to play
    Play,     // play() says where
    Failed,   // error() says why; back Outside with leave()
  };

  explicit LobbyClient(HttpSend send);
  ~LobbyClient();

  void refresh_rooms();  // GET /api/rooms; rooms() when it answers
  void create_room(const std::string& name, int people, const RoomOptions& options, const std::string& player);
  void join_room(const std::string& id, const std::string& player);
  void set_ready(bool ready);
  void leave();  // gives the seat up (if any) and goes back Outside

  // Keeps the room's long-poll going and asks where to play once it starts.
  void update();

  Stage stage() const { return stage_; }
  const std::vector<RoomInfo>& rooms() const { return rooms_; }
  bool rooms_known() const { return rooms_known_; }
  const RoomInfo& room() const { return room_; }
  std::optional<std::size_t> my_seat() const { return my_seat_; }
  bool ready() const { return ready_; }
  const std::optional<PlayInfo>& play() const { return play_; }
  const std::string& error() const { return error_; }

 private:
  void request(const HttpCall& call, std::function<void(const HttpReply&)> done);
  void fail(const std::string& why);
  void took_seat(const HttpReply& r);
  void got_room(const HttpReply& r);
  void ask_where();

  HttpSend send_;
  std::shared_ptr<bool> alive_;
  Stage stage_ = Stage::Outside;
  std::vector<RoomInfo> rooms_;
  bool rooms_known_ = false;
  RoomInfo room_;
  std::string secret_;
  std::optional<std::size_t> my_seat_;
  bool ready_ = false;
  bool polling_ = false, asking_ = false;
  std::uint64_t epoch_ = 0;  // a room left: answers about it are ignored
  std::optional<PlayInfo> play_;
  std::string error_;
};

// The text of a room's options, and back (tolerant: unknown or bad fields
// keep the defaults).
std::string room_options_json(const RoomOptions& o);
RoomOptions room_options_from_json(std::string_view json);

}  // namespace cosmic_frontier
