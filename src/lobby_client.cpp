#include "cosmic_frontier/lobby_client.hpp"

#include <npk/json/json.hpp>

namespace cosmic_frontier {
namespace {

namespace json = npk::json;

std::string text(const json::Value& v, const char* key) {
  const json::Value* f = v.find(key);
  return f && f->as_string() ? *f->as_string() : std::string();
}
std::int64_t number(const json::Value& v, const char* key, std::int64_t fallback = 0) {
  const json::Value* f = v.find(key);
  const auto n = f ? f->as_int() : std::nullopt;
  return n ? *n : fallback;
}

RoomOptions options_from(const json::Value* v) {
  RoomOptions o;
  if (!v || !v->is_object()) return o;
  if (const auto n = number(*v, "bots", -1); n >= 0 && n < 64) o.bots = static_cast<std::size_t>(n);
  if (const auto n = number(*v, "score_limit", -1); n >= 0 && n <= 255) o.score_limit = static_cast<std::uint8_t>(n);
  if (const auto n = number(*v, "time_limit", -1); n >= 0 && n <= 3600) o.time_limit_seconds = static_cast<std::uint32_t>(n);
  return o;
}

RoomInfo room_from(const json::Value& v) {
  RoomInfo r;
  r.id = text(v, "id");
  r.name = text(v, "name");
  r.game = text(v, "game");
  r.state = text(v, "state");
  r.seat_count = static_cast<int>(number(v, "seat_count"));
  r.taken = static_cast<int>(number(v, "taken"));
  r.version = static_cast<std::uint64_t>(number(v, "version"));
  r.options = options_from(v.find("options"));
  r.error = text(v, "error");
  if (const json::Value* seats = v.find("seats"); seats && seats->as_array())
    for (const json::Value& s : *seats->as_array()) {
      RoomInfo::Seat seat;
      seat.name = text(s, "name");
      const json::Value* ready = s.find("ready");
      seat.ready = ready && ready->as_bool() && *ready->as_bool();
      r.seats.push_back(seat);
    }
  return r;
}

// What the lobby said went wrong, in a few words for a person.
std::string why(const HttpReply& r) {
  if (!r.ok) return "The lobby did not answer (" + r.error + ")";
  std::string e;
  if (auto v = json::parse(r.body)) e = text(*v, "error");
  if (r.status == 409 && e == "full") return "That room is full";
  if (r.status == 409) return "That room has started";
  if (r.status == 404) return "That room is gone";
  if (r.status == 429) return "Too many requests: wait a moment";
  return "The lobby said " + std::to_string(r.status) + (e.empty() ? "" : " (" + e + ")");
}

}  // namespace

std::string room_options_json(const RoomOptions& o) {
  json::Value v;
  v.set("bots", static_cast<std::int64_t>(o.bots));
  v.set("score_limit", static_cast<std::int64_t>(o.score_limit));
  v.set("time_limit", static_cast<std::int64_t>(o.time_limit_seconds));
  return json::dump(v);
}

RoomOptions room_options_from_json(std::string_view text) {
  const auto v = json::parse(text);
  return options_from(v ? &*v : nullptr);
}

LobbyClient::LobbyClient(HttpSend send) : send_(std::move(send)), alive_(std::make_shared<bool>(true)) {}

LobbyClient::~LobbyClient() { *alive_ = false; }

void LobbyClient::request(const HttpCall& call, std::function<void(const HttpReply&)> done) {
  std::weak_ptr<bool> alive = alive_;
  send_(call, [alive, done = std::move(done)](const HttpReply& r) {
    if (auto a = alive.lock(); a && *a) done(r);
  });
}

void LobbyClient::fail(const std::string& why) {
  stage_ = Stage::Failed;
  error_ = why;
}

void LobbyClient::refresh_rooms() {
  request({"GET", "/api/rooms", "", ""}, [this](const HttpReply& r) {
    if (!r.ok || r.status != 200) {
      if (stage_ == Stage::Outside) error_ = why(r);
      return;
    }
    auto v = json::parse(r.body);
    const json::Value* list = v ? v->find("rooms") : nullptr;
    if (!list || !list->as_array()) return;
    rooms_.clear();
    for (const json::Value& one : *list->as_array()) rooms_.push_back(room_from(one));
    rooms_known_ = true;
    if (stage_ == Stage::Outside) error_.clear();
  });
}

void LobbyClient::create_room(const std::string& name, int people, const RoomOptions& options,
                              const std::string& player) {
  if (stage_ != Stage::Outside) return;
  stage_ = Stage::Joining;
  error_.clear();
  json::Value body;
  body.set("name", name);
  body.set("game", std::string("cosmic-frontier"));
  body.set("seats", static_cast<std::int64_t>(people));
  body.set("options", *json::parse(room_options_json(options)));
  const std::uint64_t epoch = epoch_;
  request({"POST", "/api/rooms", json::dump(body), ""}, [this, player, epoch](const HttpReply& r) {
    if (epoch != epoch_) return;
    if (!r.ok || r.status != 201) return fail(why(r));
    auto v = json::parse(r.body);
    if (!v) return fail("The lobby's answer was not understood");
    const std::string id = text(*v, "id");
    stage_ = Stage::Outside;  // join_room takes it from here
    join_room(id, player);
  });
}

void LobbyClient::join_room(const std::string& id, const std::string& player) {
  if (stage_ != Stage::Outside) return;
  stage_ = Stage::Joining;
  error_.clear();
  room_ = RoomInfo{};
  room_.id = id;
  json::Value body;
  body.set("name", player);
  const std::uint64_t epoch = epoch_;
  request({"POST", "/api/rooms/" + id + "/join", json::dump(body), ""}, [this, epoch](const HttpReply& r) {
    if (epoch != epoch_) return;
    took_seat(r);
  });
}

void LobbyClient::took_seat(const HttpReply& r) {
  if (!r.ok || r.status != 200) return fail(why(r));
  auto v = json::parse(r.body);
  if (!v || text(*v, "secret").empty()) return fail("The lobby's answer was not understood");
  secret_ = text(*v, "secret");
  my_seat_ = static_cast<std::size_t>(number(*v, "seat"));
  if (const json::Value* room = v->find("room"); room && room->is_object()) room_ = room_from(*room);
  ready_ = false;
  stage_ = Stage::InRoom;
  room_.version = 0;  // the first poll answers at once
}

void LobbyClient::set_ready(bool ready) {
  if (stage_ != Stage::InRoom) return;
  ready_ = ready;
  json::Value body;
  body.set("ready", ready);
  const std::uint64_t epoch = epoch_;
  request({"POST", "/api/rooms/" + room_.id + "/ready", json::dump(body), secret_}, [this, epoch](const HttpReply& r) {
    if (epoch != epoch_ || stage_ != Stage::InRoom) return;
    if (!r.ok || (r.status != 200 && r.status != 204)) error_ = why(r);
  });
}

void LobbyClient::leave() {
  if (!secret_.empty() && stage_ != Stage::Play)
    request({"POST", "/api/rooms/" + room_.id + "/leave", "", secret_}, [](const HttpReply&) {});
  ++epoch_;
  stage_ = Stage::Outside;
  secret_.clear();
  my_seat_.reset();
  ready_ = false;
  polling_ = asking_ = false;
  play_.reset();
  error_.clear();
  room_ = RoomInfo{};
}

void LobbyClient::update() {
  if (stage_ == Stage::InRoom && !polling_) {
    polling_ = true;
    const std::uint64_t epoch = epoch_;
    const std::string path = "/api/rooms/" + room_.id + "?since=" + std::to_string(room_.version) + "&wait=20";
    request({"GET", path, "", secret_}, [this, epoch](const HttpReply& r) {
      if (epoch != epoch_) return;
      polling_ = false;
      got_room(r);
    });
  }
  if (stage_ == Stage::Starting && !asking_) ask_where();
}

void LobbyClient::got_room(const HttpReply& r) {
  if (stage_ != Stage::InRoom) return;
  if (r.ok && r.status == 404) return fail("The room is gone");
  if (!r.ok || r.status != 200) return;  // the next poll tries again
  auto v = json::parse(r.body);
  if (!v) return;
  room_ = room_from(*v);
  // A failed start clears everyone's ready flag.
  if (my_seat_ && *my_seat_ < room_.seats.size()) ready_ = room_.seats[*my_seat_].ready;
  if (room_.state == "playing") stage_ = Stage::Starting;
  else if (room_.state == "finished") fail("The room's match is over");
}

void LobbyClient::ask_where() {
  asking_ = true;
  const std::uint64_t epoch = epoch_;
  request({"POST", "/api/rooms/" + room_.id + "/me", "", secret_}, [this, epoch](const HttpReply& r) {
    if (epoch != epoch_) return;
    asking_ = false;
    if (!r.ok || r.status != 200) return fail(why(r));
    auto v = json::parse(r.body);
    if (!v) return fail("The lobby's answer was not understood");
    if (text(*v, "state") != "playing") return;  // not yet: asked again on the next update
    PlayInfo p;
    const json::Value* server = v->find("server");
    p.udp = server ? text(*server, "udp") : "";
    p.seat.room_id = text(*v, "room_id");
    const auto token = parse_seat_token(text(*v, "token"));
    p.seat_index = static_cast<std::size_t>(number(*v, "seat"));
    if (p.udp.empty() || !token) return fail("The lobby did not say where to play");
    p.seat.token = *token;
    play_ = p;
    stage_ = Stage::Play;
  });
}

}  // namespace cosmic_frontier
