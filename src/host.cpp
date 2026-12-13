#include "cosmic_frontier/host.hpp"

#include <netdb.h>
#include <sys/socket.h>

#include <chrono>
#include <cstdlib>

#include <npk/session/messages.hpp>

namespace cosmic_frontier {
namespace {
constexpr int kMaxCatchUpSteps = 5;
Micros step_time(std::uint64_t step) { return static_cast<Micros>(step * 1'000'000 / kStepsPerSecond); }
}  // namespace

std::optional<npk::transport::Address> resolve_host_port(const std::string& host_port) {
  const auto colon = host_port.rfind(':');
  if (colon == std::string::npos || colon + 1 == host_port.size()) return std::nullopt;
  std::string host = host_port.substr(0, colon);
  const std::string port_text = host_port.substr(colon + 1);
  for (char c : port_text)
    if (c < '0' || c > '9') return std::nullopt;
  const long port = std::strtol(port_text.c_str(), nullptr, 10);
  if (port <= 0 || port > 65535 || host.empty()) return std::nullopt;
  if (host.size() > 2 && host.front() == '[' && host.back() == ']') host = host.substr(1, host.size() - 2);
  const auto p16 = static_cast<std::uint16_t>(port);
  if (auto a = npk::transport::Address::parse(host, p16)) return a;
  addrinfo hints{};
  hints.ai_socktype = SOCK_DGRAM;
  addrinfo* res = nullptr;
  if (getaddrinfo(host.c_str(), nullptr, &hints, &res) != 0 || !res) return std::nullopt;
  std::optional<npk::transport::Address> out;
  char text[NI_MAXHOST] = {};
  for (addrinfo* r = res; r && !out; r = r->ai_next)
    if (getnameinfo(r->ai_addr, r->ai_addrlen, text, sizeof text, nullptr, 0, NI_NUMERICHOST) == 0)
      out = npk::transport::Address::parse(text, p16);
  freeaddrinfo(res);
  return out;
}

std::optional<std::array<std::uint8_t, 16>> parse_seat_token(std::string_view hex) {
  if (hex.size() != 32) return std::nullopt;
  std::array<std::uint8_t, 16> out{};
  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (std::size_t i = 0; i < 16; ++i) {
    const int hi = nibble(hex[2 * i]), lo = nibble(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return std::nullopt;
    out[i] = static_cast<std::uint8_t>(hi * 16 + lo);
  }
  return out;
}

ServerHost::ServerHost(npk::transport::Link& link, const Level& level, const ServerMatchConfig& match,
                       const npk::transport::ServerConfig& transport)
    : server_(link, transport), match_(level, match) {}

Micros ServerHost::next_step_at() const { return start_ + step_time(steps_done_); }

void ServerHost::flush_match() {
  for (auto& o : match_.take_outgoing()) {
    if (o.reliable) server_.send_reliable(o.conn, o.data);
    else server_.send_unreliable(o.conn, o.data);
  }
  for (ConnId c : match_.take_disconnects()) server_.disconnect(c, npk::transport::DisconnectReason::ProtocolError);
}

void ServerHost::update(Micros now) {
  if (!started_) {
    started_ = true;
    start_ = now;
  }
  // Work only when a step is due: the transport acks whatever arrived each
  // time it is updated, so updating between steps only adds ack packets.
  if (now < next_step_at()) return;
  server_.update(now);
  while (auto e = server_.poll_event())
    if (e->type == npk::transport::ServerEvent::Type::Disconnected) match_.on_disconnect(e->id);
  while (auto m = server_.poll_message())
    match_.on_message(m->id, m->message.channel == npk::transport::Channel::Reliable, m->message.data);

  int steps = 0;
  while (now >= next_step_at() && steps < kMaxCatchUpSteps) {
    const auto t0 = std::chrono::steady_clock::now();
    match_.step();
    flush_match();
    server_.update(now);
    if (record_)
      step_times_.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
    ++steps_done_;
    ++steps;
  }
  if (steps == kMaxCatchUpSteps && now >= next_step_at()) {  // too far behind: skip ahead
    start_ = now - step_time(steps_done_);
  }
  flush_match();
  server_.update(now);
}

ClientHost::ClientHost(npk::transport::Link& link, const npk::transport::Address& server, const Level& level,
                       const Token& token, const npk::transport::ClientConfig& transport,
                       const ClientMatchConfig& match)
    : client_(link, server, transport), match_(level, match), token_(token) {}

ClientHost::ClientHost(npk::transport::Link& link, const npk::transport::Address& server, const Level& level,
                       const LobbySeat& seat, const npk::transport::ClientConfig& transport,
                       const ClientMatchConfig& match)
    : client_(link, server, transport), match_(level, match), token_{}, seat_(seat) {}

void ClientHost::update(Micros now, const ClientMatch::Sampler& sample) {
  if (!connecting_) {
    connecting_ = true;
    client_.connect(now);
  }
  using State = npk::transport::Client::State;
  if (match_.state() != ClientMatch::State::Playing) {
    client_.update(now);
    if (client_.state() == State::Connected && !said_hello_) {
      said_hello_ = true;
      if (seat_) {
        npk::session::msg::Join j;
        j.room = seat_->room_id;
        j.token = seat_->token;
        std::vector<std::uint8_t> join;
        npk::session::msg::encode_join(j, join);
        client_.send_reliable(join);
      }
      client_.send_reliable(match_.hello(token_));
      client_.update(now);
    }
    while (auto m = client_.poll_message())
      match_.on_message(m->channel == npk::transport::Channel::Reliable, m->data);
    return;
  }
  // Playing: the transport is updated once per input sent, after it is
  // queued, so the acks for the server's updates ride on the input packets
  // instead of going in packets of their own. What arrives is read then and
  // used at the next step.
  auto out = match_.advance(now, sample);
  for (auto& msg : out) client_.send_unreliable(msg);
  if (!out.empty() || now - last_update_ >= 100'000) {
    client_.update(now);
    last_update_ = now;
  }
  while (auto m = client_.poll_message())
    match_.on_message(m->channel == npk::transport::Channel::Reliable, m->data);
}

}  // namespace cosmic_frontier
