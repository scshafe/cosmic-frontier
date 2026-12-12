#include "cosmic_frontier/server_match.hpp"

#include <algorithm>
#include <utility>

namespace cosmic_frontier {
namespace {

constexpr std::size_t kSentHistory = 32;  // updates kept per client as possible baselines

bool same_token(const Token& a, const Token& b) {
  std::uint8_t diff = 0;  // constant time
  for (std::size_t i = 0; i < a.size(); ++i) diff = static_cast<std::uint8_t>(diff | (a[i] ^ b[i]));
  return diff == 0;
}

}  // namespace

struct ServerMatch::Client {
  ConnId conn = 0;
  std::size_t seat = 0;
  std::vector<std::optional<std::pair<std::uint32_t, Input>>> pending;  // by step mod window
  std::uint32_t newest_input_step = 0;
  bool any_input = false;
  std::uint32_t next_seq = 1;
  std::uint32_t acked = 0;
  std::array<std::pair<std::uint32_t, net::Snapshot>, kSentHistory> sent{};  // (seq, snapshot) by seq mod
  std::uint32_t malformed = 0;
};

ServerMatch::ServerMatch(const Level& level, const ServerMatchConfig& config)
    : config_(config), level_(level), level_hash_(level_hash(level)), world_(level, config.seats) {
  for (std::size_t s = 0; s < config.seats; ++s) world_.set_active(s, false);
  last_input_.resize(config.seats);
}

ServerMatch::~ServerMatch() = default;

std::size_t ServerMatch::players() const { return clients_.size(); }

ServerMatch::Client* ServerMatch::find(ConnId conn) {
  for (auto& c : clients_)
    if (c->conn == conn) return c.get();
  return nullptr;
}

void ServerMatch::bad(ConnId conn) {
  ++stats_.malformed;
  std::uint32_t count = 0;
  if (Client* c = find(conn)) {
    count = ++c->malformed;
  } else {
    auto it = std::find(strikes_conn_.begin(), strikes_conn_.end(), conn);
    if (it == strikes_conn_.end()) {
      if (strikes_conn_.size() >= 1024) {  // bounded: forget the oldest
        strikes_conn_.erase(strikes_conn_.begin());
        strikes_count_.erase(strikes_count_.begin());
      }
      strikes_conn_.push_back(conn);
      strikes_count_.push_back(0);
      it = strikes_conn_.end() - 1;
    }
    count = ++strikes_count_[static_cast<std::size_t>(it - strikes_conn_.begin())];
  }
  if (count == config_.malformed_limit) {
    ++stats_.dropped;
    disconnects_.push_back(conn);
    on_disconnect(conn);
  }
}

void ServerMatch::on_message(ConnId conn, bool reliable, std::span<const std::uint8_t> data) {
  auto type = message_type(data);
  Client* c = find(conn);
  if (type == MsgType::Hello && reliable && !c) return hello(conn, data);
  if (type == MsgType::Inputs && !reliable && c) return inputs(*c, data);
  bad(conn);
}

void ServerMatch::hello(ConnId conn, std::span<const std::uint8_t> data) {
  auto h = decode_hello(data);
  if (!h) return bad(conn);
  auto refuse = [&](RefuseReason why) {
    ++stats_.refused;
    outgoing_.push_back({conn, true, encode_refused(why)});
  };
  if (h->version != kProtocolVersion) return refuse(RefuseReason::Version);
  if (!same_token(h->token, config_.token)) return refuse(RefuseReason::Token);
  std::size_t seat = 0;
  while (seat < config_.seats && world_.player(seat).active) ++seat;
  if (seat == config_.seats) return refuse(RefuseReason::Full);

  auto c = std::make_unique<Client>();
  c->conn = conn;
  c->seat = seat;
  c->pending.resize(config_.input_window);
  world_.set_active(seat, true);
  last_input_[seat] = Input{0, world_.player(seat).yaw, 0};
  Welcome w;
  w.seat = static_cast<std::uint8_t>(seat);
  w.seats = static_cast<std::uint8_t>(config_.seats);
  w.level_hash = level_hash_;
  w.next_step = static_cast<std::uint32_t>(world_.steps());
  w.steps_per_update = config_.steps_per_update;
  outgoing_.push_back({conn, true, encode(w)});
  clients_.push_back(std::move(c));
}

void ServerMatch::inputs(Client& c, std::span<const std::uint8_t> data) {
  auto m = decode_inputs(data);
  if (!m) return bad(c.conn);
  ++stats_.input_messages;
  stats_.input_bytes += data.size();
  if (m->ack >= c.next_seq) return bad(c.conn);
  c.acked = std::max(c.acked, m->ack);
  const auto now = static_cast<std::uint32_t>(world_.steps());
  for (std::size_t i = 0; i < m->inputs.size(); ++i) {
    const std::uint32_t step = m->first_step + static_cast<std::uint32_t>(i);
    const auto ahead = static_cast<std::int32_t>(step - now);
    // The newest step heard of, used or not: a client whose inputs all come
    // too late must still be told how late, or its clock never catches up.
    if (!c.any_input || static_cast<std::int32_t>(step - c.newest_input_step) > 0) c.newest_input_step = step;
    c.any_input = true;
    if (ahead < 0) {
      ++stats_.inputs_late;
      continue;
    }
    if (static_cast<std::uint32_t>(ahead) >= config_.input_window) {
      ++stats_.inputs_far;
      continue;
    }
    auto& slot = c.pending[step % config_.input_window];
    if (!slot || slot->first != step) slot = std::make_pair(step, m->inputs[i]);  // the first copy wins
  }
}

void ServerMatch::on_disconnect(ConnId conn) {
  auto it = std::find_if(clients_.begin(), clients_.end(), [&](const auto& c) { return c->conn == conn; });
  if (it == clients_.end()) return;
  world_.set_active((*it)->seat, false);
  clients_.erase(it);
}

void ServerMatch::step() {
  const auto now = static_cast<std::uint32_t>(world_.steps());
  std::vector<Input> inputs(config_.seats);
  for (auto& c : clients_) {
    auto& slot = c->pending[now % config_.input_window];
    if (slot && slot->first == now) {
      last_input_[c->seat] = slot->second;
      ++stats_.inputs_used;
    } else {
      ++stats_.inputs_missing;
    }
    slot.reset();
    inputs[c->seat] = last_input_[c->seat];
  }
  world_.step(inputs);
  if (world_.steps() % config_.steps_per_update == 0) send_updates();
}

void ServerMatch::send_updates() {
  // Everyone's entity once; each client's list leaves out its own seat.
  std::vector<net::Entity> all;
  for (std::size_t s = 0; s < config_.seats; ++s)
    if (world_.player(s).active) all.push_back(player_entity(s, world_.player(s)));
  const auto next = static_cast<std::uint32_t>(world_.steps());
  for (auto& c : clients_) {
    UpdateMsg m;
    m.seq = c->next_seq++;
    m.last_step = next - 1;
    const auto lead = c->any_input ? static_cast<std::int32_t>(c->newest_input_step - next) : -128;
    m.input_lead = static_cast<std::int8_t>(std::clamp(lead, -128, 127));
    m.has_own = true;
    m.own = own_state(world_.player(c->seat));
    for (const auto& e : all)
      if (e.id != c->seat + 1) m.others.push_back(e);
    const net::Snapshot* baseline = nullptr;
    const auto& entry = c->sent[c->acked % kSentHistory];
    if (c->acked != 0 && entry.first == c->acked && m.seq - c->acked < 64) {
      baseline = &entry.second;
      m.baseline_seq = c->acked;
    }
    auto bytes = encode(m, baseline);
    ++stats_.updates_sent;
    stats_.update_bytes += bytes.size();
    outgoing_.push_back({c->conn, false, std::move(bytes)});
    c->sent[m.seq % kSentHistory] = {m.seq, std::move(m.others)};
  }
}

std::vector<Outgoing> ServerMatch::take_outgoing() { return std::exchange(outgoing_, {}); }
std::vector<ConnId> ServerMatch::take_disconnects() { return std::exchange(disconnects_, {}); }

}  // namespace cosmic_frontier
