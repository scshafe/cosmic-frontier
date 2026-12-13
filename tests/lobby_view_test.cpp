// The app's lobby screens, without AppKit: the lobby's address as typed, the
// new-room form, the room list and seat text (lobby_view.hpp), and the lobby
// client's handling of answers (lobby_client.hpp) on a scripted lobby.
#include <deque>
#include <functional>
#include <string>
#include <utility>

#include "check.hpp"
#include "cosmic_frontier/lobby_client.hpp"
#include "cosmic_frontier/lobby_view.hpp"

using namespace cosmic_frontier;

namespace {

// A lobby that keeps each request until the test answers it.
struct Scripted {
  struct Pending {
    HttpCall call;
    std::function<void(const HttpReply&)> done;
  };
  std::deque<Pending> pending;
  HttpSend send() {
    return [this](const HttpCall& c, std::function<void(const HttpReply&)> done) {
      pending.push_back({c, std::move(done)});
    };
  }
  // Answers the oldest request; returns its path.
  std::string answer(int status, const std::string& body) {
    if (pending.empty()) return "(none)";
    Pending p = std::move(pending.front());
    pending.pop_front();
    p.done(HttpReply{true, status, body, ""});
    return p.call.method + " " + p.call.path;
  }
};

const char* kRoom =
    R"({"id":"r1","name":"Friday","game":"cosmic-frontier","state":"open","seat_count":2,"taken":1,"version":3,)"
    R"("options":{"bots":2,"score_limit":10,"time_limit":300},)"
    R"("seats":[{"index":0,"name":"Ana","ready":true},{"index":1,"name":null,"ready":false}]})";

void addresses() {
  CHECK(lobby_base_url("cosmic-frontier.example.ts.net") == "https://cosmic-frontier.example.ts.net");
  CHECK(lobby_base_url("  https://cosmic-frontier.example.ts.net/ ") == "https://cosmic-frontier.example.ts.net");
  CHECK(lobby_base_url("http://127.0.0.1:8080") == "http://127.0.0.1:8080");
  CHECK(!lobby_base_url(""));
  CHECK(!lobby_base_url("https://"));
  CHECK(!lobby_base_url("example.com/api"));
  CHECK(!lobby_base_url("two words"));
}

void forms() {
  NewRoomForm f;
  f.name = "  Friday night ";
  auto r = check_new_room(f);
  CHECK(std::holds_alternative<NewRoom>(r));
  if (auto* room = std::get_if<NewRoom>(&r)) {
    CHECK(room->name == "Friday night");
    CHECK(room->people == 2);
    CHECK(room->options.bots == 0 && room->options.score_limit == 15 && room->options.time_limit_seconds == 600);
  }
  f.people = "8";
  f.bots = "56";
  CHECK(std::holds_alternative<NewRoom>(check_new_room(f)));
  f.bots = "57";
  CHECK(std::get<std::string>(check_new_room(f)).find("at most 64") != std::string::npos);
  f.bots = "x";
  CHECK(std::holds_alternative<std::string>(check_new_room(f)));
  f.bots = "0";
  f.people = "0";
  CHECK(std::holds_alternative<std::string>(check_new_room(f)));
  f.people = "2";
  f.score_limit = "0";
  f.minutes = "0";
  CHECK(std::get<std::string>(check_new_room(f)).find("never ends") != std::string::npos);
  f.minutes = "61";
  CHECK(std::holds_alternative<std::string>(check_new_room(f)));
  f.minutes = "5";
  f.name = "";
  CHECK(std::holds_alternative<std::string>(check_new_room(f)));
  f.name = std::string(41, 'a');
  CHECK(std::holds_alternative<std::string>(check_new_room(f)));
  CHECK(clean_label(" Ana ", kPlayerNameMax) == "Ana");
  CHECK(clean_label("a\tb", kPlayerNameMax).empty());
  CHECK(clean_label(std::string(25, 'a'), kPlayerNameMax).empty());
}

void text() {
  RoomInfo r;
  r.name = "Friday";
  r.game = "cosmic-frontier";
  r.state = "open";
  r.seat_count = 4;
  r.taken = 1;
  r.options.bots = 1;
  r.options.score_limit = 15;
  r.options.time_limit_seconds = 600;
  const auto c = room_columns(r);
  CHECK(c[0] == "Friday");
  CHECK(c[1] == "1 of 4");
  CHECK(c[2] == "1 bot, first to 15, 10 min");
  CHECK(c[3] == "Open");
  r.taken = 4;
  CHECK(room_columns(r)[3] == "Full");
  r.options = RoomOptions{3, 0, 0};
  CHECK(room_columns(r)[2] == "3 bots, no score limit, no time limit");

  RoomInfo other = r, playing = r;
  other.game = "ledgefall";
  playing.state = "playing";
  playing.name = "A";
  const auto shown = rooms_to_show({playing, other, r});
  CHECK(shown.size() == 2);
  CHECK(shown.size() == 2 && shown[0].state == "open" && shown[1].state == "playing");

  RoomInfo seats;
  seats.seats = {{"Ana", true}, {"", false}, {"Bo", false}};
  seats.options = RoomOptions{2, 10, 300};
  const auto lines = seat_lines(seats, 2);
  CHECK(lines.size() == 4);
  CHECK(lines[0] == "1. Ana, ready");
  CHECK(lines[1] == "2. (free)");
  CHECK(lines[2] == "3. Bo (you), not ready");
  CHECK(lines[3] == "2 bots, first to 10, 5 min");
}

void client() {
  // Open a room, take a seat, wait, start, learn where to play.
  Scripted lobby;
  LobbyClient c(lobby.send());
  c.create_room("Friday", 2, RoomOptions{2, 10, 300}, "Ana");
  CHECK(c.stage() == LobbyClient::Stage::Joining);
  CHECK(lobby.pending.size() == 1 && lobby.pending[0].call.body.find("\"game\":\"cosmic-frontier\"") != std::string::npos);
  CHECK(lobby.answer(201, R"({"id":"r1"})") == "POST /api/rooms");
  CHECK(lobby.answer(200, std::string(R"({"seat":0,"secret":"s3cret","room":)") + kRoom + "}") ==
        "POST /api/rooms/r1/join");
  CHECK(c.stage() == LobbyClient::Stage::InRoom);
  CHECK(c.my_seat() == std::size_t{0});
  CHECK(c.room().options.bots == 2);
  CHECK(room_status(c).find("1 of 2 seats taken") != std::string::npos);
  c.update();
  CHECK(lobby.pending.size() == 1 && lobby.pending[0].call.bearer == "s3cret");
  CHECK(lobby.pending[0].call.path.find("/api/rooms/r1?since=0&wait=20") == 0);
  c.update();  // one poll at a time
  CHECK(lobby.pending.size() == 1);
  std::string playing = kRoom;
  playing.replace(playing.find("\"open\""), 6, "\"playing\"");
  lobby.answer(200, playing);
  CHECK(c.stage() == LobbyClient::Stage::Starting);
  c.update();
  CHECK(lobby.answer(200, R"({"state":"playing","room_id":"r1","seat":0,"token":"00112233445566778899aabbccddeeff",)"
                          R"("server":{"udp":"cosmic-frontier.example.ts.net:7777"}})") == "POST /api/rooms/r1/me");
  CHECK(c.stage() == LobbyClient::Stage::Play);
  CHECK(c.play() && c.play()->udp == "cosmic-frontier.example.ts.net:7777");
  CHECK(c.play() && c.play()->seat.room_id == "r1" && c.play()->seat.token[15] == 0xff);
  c.leave();
  CHECK(c.stage() == LobbyClient::Stage::Outside);
  CHECK(lobby.pending.empty());  // a seat in a started match is not given up

  // A full room.
  Scripted full;
  LobbyClient d(full.send());
  d.join_room("r1", "Bo");
  full.answer(409, R"({"error":"full"})");
  CHECK(d.stage() == LobbyClient::Stage::Failed);
  CHECK(room_status(d) == "That room is full");
  d.leave();
  CHECK(d.stage() == LobbyClient::Stage::Outside && d.error().empty());

  // Leaving while a poll is out: the seat is given up, and the poll's late answer changes nothing.
  Scripted late;
  LobbyClient e(late.send());
  e.join_room("r1", "Bo");
  late.answer(200, std::string(R"({"seat":1,"secret":"x","room":)") + kRoom + "}");
  e.update();
  e.leave();
  CHECK(late.pending.size() == 2 && late.pending[1].call.path == "/api/rooms/r1/leave");
  late.answer(200, playing);
  CHECK(e.stage() == LobbyClient::Stage::Outside);

  // The room list.
  Scripted list;
  LobbyClient g(list.send());
  g.refresh_rooms();
  list.answer(200, std::string(R"({"rooms":[)") + kRoom + "]}");
  CHECK(g.rooms_known() && g.rooms().size() == 1 && g.rooms()[0].taken == 1);

  // Answers after the client is gone are dropped.
  Scripted gone;
  {
    LobbyClient h(gone.send());
    h.refresh_rooms();
  }
  gone.answer(200, R"({"rooms":[]})");
}

}  // namespace

int main() {
  addresses();
  forms();
  text();
  client();
  return finish("lobby_view");
}
