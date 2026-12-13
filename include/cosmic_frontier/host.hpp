#pragma once

// The matches on netplay-kit's transport: a ServerHost runs a ServerMatch on
// an npk Server, a ClientHost runs a ClientMatch on an npk Client. Both talk
// to a Link, so the same code runs over UDP (the server and bot executables)
// and over netplay-kit's simulated network (tests and cf_loadtest). Time is
// always passed in.

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <npk/transport/client.hpp>
#include <npk/transport/link.hpp>
#include <npk/transport/server.hpp>

#include "cosmic_frontier/client_match.hpp"
#include "cosmic_frontier/server_match.hpp"

namespace cosmic_frontier {

// "host:port", "[v6]:port" or "name:port" to an address (names through the
// system resolver, first answer).
std::optional<npk::transport::Address> resolve_host_port(const std::string& host_port);

// A seat the lobby gave (its /me answer while the room plays): the room and
// the seat's token, 32 hex digits from the lobby, 16 bytes here. The game
// server checks it with netplay-kit's Join, the first message sent.
struct LobbySeat {
  std::string room_id;
  std::array<std::uint8_t, 16> token{};
};
std::optional<std::array<std::uint8_t, 16>> parse_seat_token(std::string_view hex);

class ServerHost {
 public:
  ServerHost(npk::transport::Link& link, const Level& level, const ServerMatchConfig& match,
             const npk::transport::ServerConfig& transport = {});

  // Reads what arrived, runs the steps that are due (at most 5 at once, so a
  // stalled host catches up without a long freeze), sends, and flushes.
  void update(Micros now);

  // When the next step is due, for a host that sleeps between updates.
  Micros next_step_at() const;

  ServerMatch& match() { return match_; }
  npk::transport::Server& transport() { return server_; }
  // Wall-clock time of each step's work (the match step, its updates and
  // their sending), in microseconds, if recording was turned on.
  void record_step_times(bool on) { record_ = on; }
  std::vector<double>& step_times() { return step_times_; }

 private:
  void flush_match();

  npk::transport::Server server_;
  ServerMatch match_;
  bool started_ = false;
  Micros start_ = 0;
  std::uint64_t steps_done_ = 0;
  bool record_ = false;
  std::vector<double> step_times_;
};

class ClientHost {
 public:
  ClientHost(npk::transport::Link& link, const npk::transport::Address& server, const Level& level,
             const Token& token, const npk::transport::ClientConfig& transport = {},
             const ClientMatchConfig& match = {});

  // Through the lobby: Join with the seat first, then the game's Hello.
  ClientHost(npk::transport::Link& link, const npk::transport::Address& server, const Level& level,
             const LobbySeat& seat, const npk::transport::ClientConfig& transport = {},
             const ClientMatchConfig& match = {});

  void update(Micros now, const ClientMatch::Sampler& sample);

  ClientMatch& match() { return match_; }
  const ClientMatch& match() const { return match_; }
  npk::transport::Client& transport() { return client_; }
  const npk::transport::Client& transport() const { return client_; }

 private:
  npk::transport::Client client_;
  ClientMatch match_;
  Token token_;
  std::optional<LobbySeat> seat_;
  bool connecting_ = false;
  bool said_hello_ = false;
  Micros last_update_ = 0;
};

}  // namespace cosmic_frontier
