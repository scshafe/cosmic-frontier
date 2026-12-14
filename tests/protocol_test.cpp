// The game's messages: round trips and refusals.
#include <cmath>
#include <cstdlib>
#include <random>

#include "check.hpp"
#include "cosmic_frontier/protocol.hpp"

using namespace cosmic_frontier;

int main() {
  {
    Hello h;
    for (std::size_t i = 0; i < kTokenBytes; ++i) h.token[i] = static_cast<std::uint8_t>(i * 7);
    auto b = encode(h);
    auto back = decode_hello(b);
    CHECK(back && back->token == h.token && back->version == kProtocolVersion);
    b.push_back(0);
    CHECK(!decode_hello(b));
  }
  {
    Welcome w{kProtocolVersion, 3, 8, 0x0123456789abcdefull, 123456, 2};
    auto back = decode_welcome(encode(w));
    CHECK(back && back->seat == 3 && back->seats == 8 && back->level_hash == w.level_hash &&
          back->next_step == 123456 && back->steps_per_update == 2);
    Welcome bad = w;
    bad.seat = 8;
    CHECK(!decode_welcome(encode(bad)));
  }
  {
    CHECK(decode_refused(encode_refused(RefuseReason::Full)) == RefuseReason::Full);
    std::uint8_t junk[2] = {3, 9};
    CHECK(!decode_refused(junk));
  }
  {
    InputsMsg m;
    m.ack = 300;
    m.first_step = 0xfffffffe;  // wraps
    m.inputs = {Input{1, 2, 3}, Input{4, 65535, -16384}, Input{255, 0, 16384}};
    m.inputs[1].selected = Slot::Plasma;
    auto b = encode(m);
    CHECK(b.size() <= 24);
    auto back = decode_inputs(b);
    CHECK(back && back->ack == 300 && back->first_step == m.first_step && back->inputs == m.inputs);
    InputsMsg none = m;
    none.inputs.clear();
    CHECK(!decode_inputs(encode(none)));
    InputsMsg bad_pitch = m;
    bad_pitch.inputs[0].pitch = 20000;
    CHECK(!decode_inputs(encode(bad_pitch)));
    auto extra = b;
    extra.push_back(0);
    CHECK(!decode_inputs(extra));
    // A fire input carries its view delay (one byte more); others do not.
    InputsMsg fire = m;
    fire.inputs[1].buttons = kFire | kForward;
    fire.inputs[1].view_delay = 97;
    fire.inputs[0].view_delay = 0;
    auto fb = encode(fire);
    auto fback = decode_inputs(fb);
    CHECK(fback && fback->inputs == fire.inputs && fb.size() == b.size() + 1);
    InputsMsg stray = m;  // a view delay without fire is not sent
    stray.inputs[0].view_delay = 5;
    auto sback = decode_inputs(encode(stray));
    CHECK(sback && sback->inputs[0].view_delay == 0);
  }
  {  // players as entities: position to 1/64 m, yaw and pitch to 8 bits
    PlayerState p;
    p.pos[0] = 12.34f;
    p.pos[1] = -0.5f;
    p.pos[2] = -1999.0f;
    p.yaw = 0x1234;
    p.pitch = -8000;
    p.on_ground = true;
    p.boosting = true;
    PlayerState q = player_from_entity(player_entity(5, p));
    CHECK(q.boosting);
    CHECK(player_entity(5, p).id == 6);
    for (int i = 0; i < 3; ++i) CHECK(std::fabs(q.pos[i] - p.pos[i]) <= 1.0f / 128);
    CHECK(q.yaw == 0x1200);
    CHECK(q.on_ground);
    CHECK(std::abs(q.pitch - p.pitch) < 256);
    PlayerState own;
    own.pos[0] = 1.5f + 3.0f / 512;
    own.vel[2] = -6.0f + 1.0f / 256;
    own.on_ground = true;
    own.fuel = 37;
    PlayerState o = player_from_own(own_state(own), 1, 2);
    CHECK(o.pos[0] == own.pos[0] && o.vel[2] == own.vel[2] && o.on_ground && o.yaw == 1 && o.pitch == 2);
    CHECK(o.fuel == 37);
  }
  {  // updates, with and without a baseline
    UpdateMsg m;
    m.seq = 40;
    m.last_step = 9001;
    m.input_lead = -3;
    m.has_own = true;
    m.own.pos[0] = -512000;
    m.own.vel[1] = 32767;
    m.own.on_ground = true;
    m.own.fuel = kBoostFuelSteps;
    PlayerState a, b;
    a.pos[0] = 3;
    b.pos[2] = -7;
    m.others = {player_entity(0, a), player_entity(2, b)};
    auto bytes = encode(m, nullptr);
    auto back = decode_update(bytes, nullptr);
    CHECK(back && back->seq == 40 && back->baseline_seq == 0 && back->last_step == 9001 && back->input_lead == -3);
    CHECK(back && back->own == m.own && back->others == m.others);

    net::Snapshot base = m.others;
    m.seq = 45;
    m.baseline_seq = 40;
    m.others[1].values[0] += 5;
    auto delta = encode(m, &base);
    CHECK(delta.size() < bytes.size());
    auto head = peek_update(delta);
    CHECK(head && head->baseline_seq == 40);
    auto d = decode_update(delta, &base);
    CHECK(d && d->others == m.others);
    CHECK(!decode_update(delta, nullptr));  // the baseline is needed
  }
  {  // updates with health, shots and events; and the same while down
    UpdateMsg m;
    m.seq = 7;
    m.last_step = 300;
    m.has_own = true;
    m.health = 60;
    const auto plain = encode(m, nullptr);
    m.shots = {ShotEvent{3, {1.5f, 2.0f, -20.25f}}, ShotEvent{63, {-100.0f, 0.0f, 99.984375f}}};
    m.first_event_id = 65535;  // the ids wrap
    m.events = {GameEvent{EventType::Hit, 3, 0, 20, false}, GameEvent{EventType::Hit, 0, 3, 40, true},
                GameEvent{EventType::Kill, 0, 3, 0, true}};
    auto bytes = encode(m, nullptr);
    CHECK(bytes.size() <= plain.size() + 2 * 8 + 3 * 3 + 3);
    auto back = decode_update(bytes, nullptr);
    CHECK(back && back->health == 60 && back->shots == m.shots && back->events == m.events &&
          back->first_event_id == 65535);
    UpdateMsg down;
    down.seq = 8;
    down.has_own = false;
    down.health = 0;
    down.respawn_in = 123;
    auto dback = decode_update(encode(down, nullptr), nullptr);
    CHECK(dback && !dback->has_own && dback->health == 0 && dback->respawn_in == 123);
    // Malformed: health over the maximum, a hit of no damage.
    UpdateMsg bad = m;
    bad.health = 101;
    CHECK(!decode_update(encode(bad, nullptr), nullptr));
    bad = m;
    bad.events[0].damage = 0;
    CHECK(!decode_update(encode(bad, nullptr), nullptr));
  }
  {
    UpdateMsg m;
    m.seq = 1;
    m.equipment |= slot_bit(Slot::Plasma);
    m.pickup = true;
    m.bolts = {{63, 65535, {1.5f, -3.25f, 10}}};
    auto bytes = encode(m, nullptr);
    auto back = decode_update(bytes, nullptr);
    CHECK(back && back->equipment == m.equipment && back->pickup && back->bolts == m.bolts);
    bytes.pop_back();
    CHECK(!decode_update(bytes, nullptr));
    m.bolts.resize(kMaxBolts + 1);
    CHECK(!decode_update(encode(m, nullptr), nullptr));
  }
  {  // tokens
    auto t = parse_token("00112233445566778899aabbccddeeFF");
    CHECK(t && (*t)[0] == 0x00 && (*t)[1] == 0x11 && (*t)[15] == 0xff && (*t)[16] == 0 && (*t)[31] == 0);
    // The deploy host's generated form: 32 bytes as unpadded base64url.
    auto b = parse_token("AAgQGCAoMDhASFBYYGhweICIkJigqLC4wMjQ2ODo8Pg");
    CHECK(b.has_value());
    if (b)
      for (std::size_t i = 0; i < 32; ++i) CHECK((*b)[i] == i * 8);
    auto ones = parse_token("__________________________________________8");
    CHECK(ones && (*ones)[0] == 0xff && (*ones)[31] == 0xff);
    CHECK(!parse_token("__________________________________________9"));  // not canonical: stray low bits
    CHECK(!parse_token("AAgQGCAoMDhASFBYYGhweICIkJigqLC4wMjQ2ODo8P="));  // padding is not base64url here
    CHECK(!parse_token("AAgQGCAoMDhASFBYYGhweICIkJigqLC4wMjQ2ODo8P+"));  // '+' is the other alphabet
    CHECK(!parse_token("00112233445566778899aabbccddeef"));
    CHECK(!parse_token("00112233445566778899aabbccddeefg"));
    CHECK(!parse_token(""));
  }
  {  // garbage never crashes
    std::mt19937 rng(3);
    for (int i = 0; i < 20000; ++i) {
      std::vector<std::uint8_t> junk(rng() % 80);
      for (auto& x : junk) x = static_cast<std::uint8_t>(rng());
      if (!junk.empty()) junk[0] = static_cast<std::uint8_t>(1 + rng() % 5);
      (void)decode_hello(junk);
      (void)decode_welcome(junk);
      (void)decode_inputs(junk);
      (void)peek_update(junk);
      (void)decode_update(junk, nullptr);
    }
  }
  return finish("protocol");
}
