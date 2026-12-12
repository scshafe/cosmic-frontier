#include "cosmic_frontier/host.hpp"

#include <chrono>

namespace cosmic_frontier {
namespace {
constexpr int kMaxCatchUpSteps = 5;
Micros step_time(std::uint64_t step) { return static_cast<Micros>(step * 1'000'000 / kStepsPerSecond); }
}  // namespace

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
