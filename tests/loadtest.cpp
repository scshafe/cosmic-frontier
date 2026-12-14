// cf_loadtest: one server and N wander bots in one process on netplay-kit's
// simulated network (docs/design.md, "Efficiency budgets and how they are
// measured"). Everything but the step timing is exactly repeatable: the
// network, the transport and the bots are seeded and run on virtual time.
//
//   cf_loadtest --players 8 [--seconds 20] [--check] [--json] [--no-damage] [--hosted]
//
// The bots wander and fight (milestone 4). --no-damage measures the worst
// case for bytes and time: everyone keeps shooting and nobody goes down, so
// every player is simulated and sent all the time.
//
// --hosted runs the match as cf_gameserver does, behind netplay-kit's game
// server (one room, its seats' tokens, Join), updated every millisecond as
// its loop is while packets keep arriving: to compare the bytes on the wire
// with cf_server's own host, which updates the transport only at step times.
// Server time per step is not measured there.
//
// --check exits 1 when a budget is broken: bytes exactly, server time per
// step at twice its budget (shared machines are noisy).
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#ifdef CF_WITH_LOBBY
#include <npk/gameserver/game_server.hpp>
#include <npk/http/client.hpp>
#endif
#include <npk/transport/sim_link.hpp>

#include "check.hpp"
#include "cosmic_frontier/bot.hpp"
#include "cosmic_frontier/host.hpp"
#ifdef CF_WITH_LOBBY
#include "cosmic_frontier/hosted.hpp"
#endif

using namespace cosmic_frontier;
namespace nt = npk::transport;

namespace {

struct Budget {
  double down_payload;  // bytes per player per second, game payload
  double up_payload;
  double step_us;       // server time per step, median
};

Budget budget_for(std::size_t players) {
  // docs/design.md, "Efficiency budgets": 8 players and 64 (everyone sent to
  // everyone). Counts in between use the 64-player budget.
  if (players <= 8) return {3500, 2500, 500};
  return {16000, 2500, 4000};
}

constexpr double kWireOverhead = 48;  // IPv6 + UDP headers per datagram

}  // namespace

int main(int argc, char** argv) {
  std::size_t players = 8;
  double seconds = 20;
  bool check = false, json = false, damage = true, hosted = false;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--players") && i + 1 < argc) players = static_cast<std::size_t>(std::atoi(argv[++i]));
    else if (!std::strcmp(argv[i], "--seconds") && i + 1 < argc) seconds = std::atof(argv[++i]);
    else if (!std::strcmp(argv[i], "--check")) check = true;
    else if (!std::strcmp(argv[i], "--json")) json = true;
    else if (!std::strcmp(argv[i], "--no-damage")) damage = false;
    else if (!std::strcmp(argv[i], "--hosted")) hosted = true;
    else {
      std::fprintf(stderr, "usage: cf_loadtest --players N [--seconds S] [--check] [--json] [--no-damage] [--hosted]\n");
      return 2;
    }
  }
  if (players == 0 || players > kMaxPlayers) {
    std::fprintf(stderr, "players must be 1..64\n");
    return 2;
  }

  const Level level = must_load(CF_LEVELS_DIR "/box.level");
  nt::SimNetwork net(12345);
  nt::LinkConditions cond;
  cond.drop = 0.01;
  cond.delay = 20'000;
  cond.jitter = 5'000;
  net.set_default_conditions(cond);

  Token token;
  token.fill(0x5a);
  ServerMatchConfig mc;
  mc.seats = players;
  mc.token = token;
  mc.damage = damage;
  // One endless match: the measurement is of fighting, not of end screens.
  // The scoreboard still changes with every take-down and is sent as usual.
  mc.score_limit = 0;
  mc.time_limit_steps = 0;
  nt::ServerConfig sc;
  sc.seed = 1;
  sc.max_connections = players + 4;
  const auto server_addr = nt::Address::v4(10, 0, 0, 1, 7777);
  auto server_link = net.make_link(server_addr);
  std::optional<ServerHost> host;
  const ServerMatch* room = nullptr;              // hosted: the game server's one room's match
  std::function<void(Micros)> update_hosted;   // hosted: the game server's loop
  std::vector<LobbySeat> seats(players);
  if (!hosted) {
    host.emplace(*server_link, level, mc, sc);
  } else {
#ifndef CF_WITH_LOBBY
    std::fprintf(stderr, "--hosted needs the lobby's parts (CF_BUILD_LOBBY, Linux)\n");
    return 2;
#else
    std::shared_ptr<npk::gameserver::GameServer> game_server;
    npk::gameserver::GameServerConfig gc;
    auto make = match_factory(level);
    gc.match_factory = [&, make](npk::session::MatchIo& io, std::size_t n, const npk::json::Value& o) {
      auto m = make(io, n, o);
      room = &static_cast<HostedMatch*>(m.get())->match();
      return m;
    };
    gc.control_secret = "load-test-control-secret-0123456789";
    gc.control_bind = nt::Address::loopback_v4(0);
    gc.max_seats = kMaxPlayers;
    gc.transport = sc;
    std::string err;
    game_server = npk::gameserver::GameServer::create(*server_link, gc, &err);
    if (!game_server) {
      std::fprintf(stderr, "game server: %s\n", err.c_str());
      return 1;
    }
    // The lobby's part: a room with a token per seat.
    std::string body = "{\"room_id\":\"load\",\"options\":{\"score_limit\":0,\"time_limit\":0},\"seats\":[";
    for (std::size_t i = 0; i < players; ++i) {
      char hex[33];
      std::snprintf(hex, sizeof hex, "%016llx%016llx", 0x5a5a5a5a5a5a5a5aull, static_cast<unsigned long long>(i + 1));
      body += std::string(i ? "," : "") + "{\"token\":\"" + hex + "\"}";
      seats[i].room_id = "load";
      seats[i].token = *parse_seat_token(hex);
    }
    body += "]}";
    npk::http::Client caller;
    npk::http::OutgoingRequest q;
    q.method = "POST";
    q.path = "/rooms";
    q.body = body;
    q.headers.emplace_back("Authorization", "Bearer " + gc.control_secret);
    int status = 0;
    caller.request(game_server->control_address(), "gameserver", q, 0, [&](const npk::http::Result& r) { status = r.status; });
    for (int i = 0; i < 100000 && status == 0; ++i) {
      game_server->update(0);
      caller.update(0);
    }
    if (status != 201 || !room) {
      std::fprintf(stderr, "the game server did not take the room (%d)\n", status);
      return 1;
    }
    if (!damage) std::fprintf(stderr, "--no-damage is not available with --hosted\n");
    update_hosted = [game_server](Micros now) { game_server->update(now); };
#endif
  }
  auto stats = [&]() -> const ServerMatchStats& { return host ? host->match().stats() : room->stats(); };

  std::vector<std::unique_ptr<nt::SimLink>> links;
  std::vector<std::unique_ptr<ClientHost>> clients;
  std::vector<WanderBot> bots;
  for (std::size_t i = 0; i < players; ++i) {
    links.push_back(net.make_link(nt::Address::v4(10, 0, 1, static_cast<std::uint8_t>(i + 1), 40000)));
    nt::ClientConfig cc;
    cc.seed = 100 + i;
    if (hosted) clients.push_back(std::make_unique<ClientHost>(*links.back(), server_addr, level, seats[i], cc));
    else clients.push_back(std::make_unique<ClientHost>(*links.back(), server_addr, level, token, cc));
    bots.emplace_back(900 + i, level);
  }

  const Micros warmup = 3'000'000;
  const Micros end = warmup + static_cast<Micros>(seconds * 1e6);
  ServerMatchStats s0{};
  nt::LinkStats down0{};
  std::uint64_t up_bytes0 = 0, up_dgrams0 = 0;
  std::size_t steps0 = 0;
  std::vector<ClientMatchStats> c0(players);
  if (host) host->record_step_times(true);
  std::vector<double> no_times;
  auto step_times = [&]() -> std::vector<double>& { return host ? host->step_times() : no_times; };
  for (Micros now = 0; now < end; now += 1000) {
    net.advance(1000);
    if (host) host->update(now);
    else update_hosted(now);
    for (std::size_t i = 0; i < players; ++i)
      clients[i]->update(now, [&](const PlayerState& self) { return bots[i].think(self, clients[i]->match()); });
    if (now + 1000 >= warmup && now < warmup) {
      s0 = stats();
      down0 = server_link->stats();
      for (auto& l : links) up_bytes0 += l->stats().sent_bytes, up_dgrams0 += l->stats().sent_datagrams;
      steps0 = step_times().size();
      for (std::size_t i = 0; i < players; ++i) c0[i] = clients[i]->match().stats();
    }
  }

  const double per = 1.0 / (static_cast<double>(players) * seconds);
  const auto& s1 = stats();
  const auto& down1 = server_link->stats();
  std::uint64_t up_bytes1 = 0, up_dgrams1 = 0;
  for (auto& l : links) up_bytes1 += l->stats().sent_bytes, up_dgrams1 += l->stats().sent_datagrams;
  const double down_payload = static_cast<double>(s1.update_bytes - s0.update_bytes) * per;
  const double down_udp = static_cast<double>(down1.sent_bytes - down0.sent_bytes) * per;
  const double down_wire = down_udp + kWireOverhead * static_cast<double>(down1.sent_datagrams - down0.sent_datagrams) * per;
  const double up_payload = static_cast<double>(s1.input_bytes - s0.input_bytes) * per;
  const double up_udp = static_cast<double>(up_bytes1 - up_bytes0) * per;
  const double up_wire = up_udp + kWireOverhead * static_cast<double>(up_dgrams1 - up_dgrams0) * per;

  std::vector<double> times(step_times().begin() + static_cast<long>(steps0), step_times().end());
  std::sort(times.begin(), times.end());
  const double median = times.empty() ? 0 : times[times.size() / 2];
  const double p99 = times.empty() ? 0 : times[times.size() * 99 / 100];

  std::uint64_t corrections = 0, updates = 0, joined = 0;
  double corr_dist = 0;
  for (std::size_t i = 0; i < players; ++i) {
    const auto& st = clients[i]->match().stats();
    corrections += st.corrections - c0[i].corrections;
    corr_dist += st.correction_distance_sum - c0[i].correction_distance_sum;
    updates += st.updates - c0[i].updates;
    if (clients[i]->match().state() == ClientMatch::State::Playing) ++joined;
  }
  const double used = static_cast<double>(s1.inputs_used - s0.inputs_used);
  const double minute = 60.0 / seconds;
  const double shots_min = static_cast<double>(s1.shots - s0.shots) * minute;
  const double hits_min = static_cast<double>(s1.hits - s0.hits) * minute;
  const double kills_min = static_cast<double>(s1.kills - s0.kills) * minute;
  const auto rifle = s1.shots - s0.shots - (s1.plasma_shots - s0.plasma_shots);
  const double rewind_ms = rifle ? static_cast<double>(s1.rewound_steps - s0.rewound_steps) /
                                      static_cast<double>(rifle) * 1000.0 / kStepsPerSecond : 0.0;
  const double missing = static_cast<double>(s1.inputs_missing - s0.inputs_missing);

  if (std::getenv("CF_DEBUG"))
    for (std::size_t i = 0; i < players; ++i) {
      const auto& st = clients[i]->match().stats();
      std::fprintf(stderr, "client %zu seat %zu: next_step %u server %llu updates %llu jumps %llu corr %llu undecodable %llu stale %llu\n", i,
                   clients[i]->match().seat(), clients[i]->match().next_step(),
                   static_cast<unsigned long long>(host ? host->match().world().steps() : room->world().steps()),
                   static_cast<unsigned long long>(st.updates), static_cast<unsigned long long>(st.clock_jumps),
                   static_cast<unsigned long long>(st.corrections), static_cast<unsigned long long>(st.updates_undecodable),
                   static_cast<unsigned long long>(st.updates_stale));
    }
  if (json) {
    std::printf(
        "{\"players\": %zu, \"damage\": %s, \"seconds\": %.0f, \"down_payload\": %.1f, \"down_udp\": %.1f, \"down_wire\": %.1f, "
        "\"up_payload\": %.1f, \"up_udp\": %.1f, \"up_wire\": %.1f, \"step_us_median\": %.1f, \"step_us_p99\": %.1f, "
        "\"corrections_per_player_s\": %.3f, \"inputs_missing_pct\": %.2f, \"shots_per_min\": %.0f, "
        "\"hits_per_min\": %.0f, \"kills_per_min\": %.0f}\n",
        players, damage ? "true" : "false", seconds, down_payload, down_udp, down_wire, up_payload, up_udp, up_wire, median, p99,
        static_cast<double>(corrections) * per, 100 * missing / std::max(1.0, used + missing), shots_min, hits_min,
        kills_min);
  } else {
    std::printf("cf_loadtest: %zu players%s%s, %.0f s after %.0f s warm-up; 20 ms delay, 5 ms jitter, 1%% loss\n",
                players, damage ? "" : " (no damage: everyone stays up)",
                hosted ? " behind netplay-kit's game server" : "", seconds, warmup / 1e6);
    std::printf("  server to each player: %7.0f B/s game payload, %7.0f B/s UDP, %7.0f B/s on the wire\n",
                down_payload, down_udp, down_wire);
    std::printf("  each player to server: %7.0f B/s game payload, %7.0f B/s UDP, %7.0f B/s on the wire\n",
                up_payload, up_udp, up_wire);
    std::printf("  server time per step: median %.1f us, p99 %.1f us (%zu steps)\n", median, p99, times.size());
    std::printf("  updates per player per second: %.1f; corrections per player per second: %.3f (mean %.3f m)\n",
                static_cast<double>(updates) * per, static_cast<double>(corrections) * per,
                corrections ? corr_dist / static_cast<double>(corrections) : 0.0);
    std::printf("  player-steps without their input: %.2f%%\n", 100 * missing / std::max(1.0, used + missing));
    std::printf("  the match, per minute: %.0f shots, %.0f hits, %.0f take-downs; shots judged %.0f ms back on average\n",
                shots_min, hits_min, kills_min, rewind_ms);
  }

  int failures = 0;
  if (joined != players) {
    std::fprintf(stderr, "only %llu of %zu bots joined\n", static_cast<unsigned long long>(joined), players);
    ++failures;
  }
  if (check) {
    const Budget b = budget_for(players);
    auto over = [&](const char* what, double v, double limit) {
      if (v > limit) {
        std::fprintf(stderr, "over budget: %s %.1f > %.1f\n", what, v, limit);
        ++failures;
      }
    };
    over("server to player, game payload B/s", down_payload, b.down_payload);
    over("player to server, game payload B/s", up_payload, b.up_payload);
    over("server time per step, median us (twice the budget)", median, 2 * b.step_us);
    // The bots must fight: shots that hit and players taken down.
    if (players >= 2 && (s1.hits == s0.hits || (damage && s1.kills == s0.kills))) {
      std::fprintf(stderr, "the bots did not fight: %.0f hits and %.0f take-downs a minute\n", hits_min, kills_min);
      ++failures;
    }
  }
  return failures ? 1 : 0;
}
