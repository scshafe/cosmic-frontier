#include "cosmic_frontier/hosted.hpp"

#include <npk/json/json.hpp>

namespace cosmic_frontier {
namespace {

namespace json = npk::json;
using npk::transport::Micros;

constexpr int kMaxCatchUpSteps = 5;
Micros step_time(std::uint64_t step) { return static_cast<Micros>(step * 1'000'000 / kStepsPerSecond); }

}  // namespace

std::optional<RoomOptions> parse_room_options(const json::Value& options, std::size_t people) {
  RoomOptions o;
  if (people == 0 || people > kMaxPlayers) return std::nullopt;
  if (const std::string* s = options.as_string()) {
    if (!s->empty()) return std::nullopt;
  } else if (const json::Value::Object* obj = options.as_object()) {
    for (const auto& [key, value] : *obj) {
      const auto n = value.as_int();
      if (!n) return std::nullopt;
      if (key == "bots" && *n >= 0 && *n < static_cast<std::int64_t>(kMaxPlayers))
        o.bots = static_cast<std::size_t>(*n);
      else if (key == "score_limit" && *n >= 0 && *n <= 255)
        o.score_limit = static_cast<std::uint8_t>(*n);
      else if (key == "time_limit" && *n >= 0 && *n <= 3600)
        o.time_limit_seconds = static_cast<std::uint32_t>(*n);
      else
        return std::nullopt;
    }
  } else if (!options.is_null()) {
    return std::nullopt;
  }
  if (people + o.bots > kMaxPlayers) return std::nullopt;
  return o;
}

namespace {

ServerMatchConfig config_for(std::size_t people, const RoomOptions& o, std::uint64_t bot_seed) {
  ServerMatchConfig c;
  c.seats = people + o.bots;
  c.fill = c.seats;
  c.reserved = people;
  c.single_match = true;
  c.score_limit = o.score_limit;
  c.time_limit_steps = o.time_limit_seconds * kStepsPerSecond;
  c.bot_seed = bot_seed;
  return c;
}

}  // namespace

HostedMatch::HostedMatch(npk::session::MatchIo& io, const Level& level, std::size_t people,
                         const RoomOptions& options, std::uint64_t bot_seed)
    : io_(io), match_(level, config_for(people, options, bot_seed)), people_(people), seat_conn_(people) {}

bool HostedMatch::add_player(npk::transport::ConnectionId id, std::size_t seat) {
  // A person may come back to their seat at any time until the match is over.
  if (seat >= people_ || seat_conn_[seat] || match_.finished()) return false;
  seat_conn_[seat] = id;
  match_.assign(id, seat);  // their Hello, next, takes the seat
  return true;
}

bool HostedMatch::seat_connected(std::size_t seat) const { return seat < people_ && seat_conn_[seat].has_value(); }

void HostedMatch::remove_player(npk::transport::ConnectionId id) {
  for (auto& c : seat_conn_)
    if (c == id) c.reset();
  match_.on_disconnect(id);
  flush();
}

void HostedMatch::on_message(npk::transport::ConnectionId id, const npk::transport::Message& m) {
  match_.on_message(id, m.channel == npk::transport::Channel::Reliable, m.data);
  flush();
}

void HostedMatch::flush() {
  for (auto& o : match_.take_outgoing()) {
    if (o.reliable) io_.send_reliable(o.conn, o.data);
    else io_.send_unreliable(o.conn, o.data);
  }
  for (ConnId c : match_.take_disconnects()) {
    for (auto& s : seat_conn_)
      if (s == c) s.reset();
    io_.disconnect(c, npk::transport::DisconnectReason::ProtocolError);
  }
}

void HostedMatch::update(Micros now) {
  if (!started_) {
    started_ = true;
    start_ = now;
  }
  int steps = 0;
  while (!match_.finished() && now >= start_ + step_time(steps_done_) && steps < kMaxCatchUpSteps) {
    match_.step();
    flush();
    ++steps_done_;
    ++steps;
  }
  if (steps == kMaxCatchUpSteps && now >= start_ + step_time(steps_done_))  // too far behind: skip ahead
    start_ = now - step_time(steps_done_);
}

std::optional<Micros> HostedMatch::next_wake() const {
  if (!started_ || match_.finished()) return std::nullopt;
  return start_ + step_time(steps_done_);
}

bool HostedMatch::done() const { return match_.finished(); }

HostedMatch::End HostedMatch::end() const {
  switch (match_.end()) {
    case MatchEnd::None: return End::None;
    case MatchEnd::Completed: return End::Completed;
    case MatchEnd::Abandoned: return End::Abandoned;
    case MatchEnd::NoShow: return End::NoShow;
  }
  return End::None;
}

std::uint64_t HostedMatch::frames() const { return steps_done_; }

bool HostedMatch::seat_joined(std::size_t seat) const { return seat < people_ && match_.seat_ever_joined(seat); }

std::string HostedMatch::result_json() const {
  const auto& rows = match_.scores();
  json::Value scores = json::Value(json::Value::Array{});
  for (std::size_t s : standings(rows)) {
    json::Value row;
    row.set("seat", static_cast<std::int64_t>(s));
    row.set("bot", rows[s].bot);
    row.set("kills", static_cast<std::int64_t>(rows[s].kills));
    row.set("deaths", static_cast<std::int64_t>(rows[s].deaths));
    scores.push_back(std::move(row));
  }
  json::Value won = json::Value(json::Value::Array{});
  if (match_.end() == MatchEnd::Completed)
    for (std::size_t s : winners(rows)) won.push_back(static_cast<std::int64_t>(s));
  json::Value v;
  v.set("scores", std::move(scores));
  v.set("winners", std::move(won));
  return json::dump(v);
}

npk::gameserver::MatchFactory match_factory(const Level& level) {
  auto seed = std::make_shared<std::uint64_t>(1);
  return [level, seed](npk::session::MatchIo& io, std::size_t seats,
                       const json::Value& options) -> std::unique_ptr<npk::gameserver::HostedMatch> {
    const auto o = parse_room_options(options, seats);
    if (!o) return nullptr;
    return std::make_unique<HostedMatch>(io, level, seats, *o, (*seed)++);
  };
}

}  // namespace cosmic_frontier
