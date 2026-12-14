// The client library: matrices, meshes, the level as boxes, and a GameClient
// playing against a real server host on netplay-kit's simulated network.
#include <algorithm>
#include <cmath>
#include <memory>

#include <npk/transport/sim_link.hpp>

#include "check.hpp"
#include "cosmic_frontier/client/game_client.hpp"

using namespace cosmic_frontier;
using namespace cosmic_frontier::client;
namespace nt = npk::transport;

namespace {
bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) < eps; }
std::array<float, 4> clip(const Mat4& vp, float x, float y, float z) { return vp * std::array<float, 4>{x, y, z, 1}; }
}  // namespace

int main() {
  constexpr float kPi = 3.14159265f;
  {  // The camera: a point straight ahead lands in the middle of the screen,
     // at a depth between 0 and 1; one behind is clipped; turning left moves
     // things to the right.
    const Mat4 p = perspective(kPi / 2, 1.0f, 0.1f, 100.0f);
    const auto ahead = clip(p * view_matrix({0, 0, 0}, 0, 0), 0, 0, -10);
    CHECK(near(ahead[0] / ahead[3], 0) && near(ahead[1] / ahead[3], 0));
    CHECK(ahead[2] / ahead[3] > 0 && ahead[2] / ahead[3] < 1);
    CHECK(clip(p * view_matrix({0, 0, 0}, 0, 0), 0, 0, 10)[3] < 0);
    const auto turned = clip(p * view_matrix({0, 0, 0}, 0.3f, 0), 0, 0, -10);
    CHECK(turned[0] / turned[3] > 0.1f);
    const auto up = clip(p * view_matrix({0, 0, 0}, 0, 0.3f), 0, 0, -10);  // looking up: the point drops
    CHECK(up[1] / up[3] < -0.1f);
    const auto moved = clip(p * view_matrix({0, 1.6f, 5}, 0, 0), 0, 1.6f, 0);
    CHECK(near(moved[0] / moved[3], 0) && near(moved[1] / moved[3], 0));
    // Yaw 90 degrees looks along -X.
    const auto left = clip(p * view_matrix({0, 0, 0}, kPi / 2, 0), -10, 0, 0);
    CHECK(near(left[0] / left[3], 0, 1e-3f) && left[3] > 0);
  }
  {  // Meshes: a closed cube of 12 triangles, a capsule of the player's size.
    const Mesh c = cube_mesh();
    CHECK(c.vertices.size() == 24 * 6 && c.indices.size() == 36);
    const Mesh cap = capsule_mesh();
    float lo = 10, hi = -10, rmax = 0;
    for (std::size_t i = 0; i < cap.vertices.size(); i += 6) {
      lo = std::min(lo, cap.vertices[i + 1]);
      hi = std::max(hi, cap.vertices[i + 1]);
      rmax = std::max(rmax, std::sqrt(cap.vertices[i] * cap.vertices[i] + cap.vertices[i + 2] * cap.vertices[i + 2]));
    }
    CHECK(near(lo, 0, 1e-4f) && near(hi, kPlayerHeight, 1e-4f) && near(rmax, kPlayerRadius, 1e-4f));
    for (auto i : cap.indices) CHECK(i < cap.vertices.size() / 6);
    CHECK(cap.vertices.size() / 6 < 65536);
  }
  const Level box = must_load(CF_LEVELS_DIR "/box.level");
  {  // The level's boxes: the floor's unit cube becomes 41 x 1 x 41 m at y -0.5.
    auto boxes = level_boxes(box);
    CHECK(boxes.size() == box.boxes.size());
    const auto corner = boxes[0].model * std::array<float, 4>{0.5f, 0.5f, 0.5f, 1};
    CHECK(near(corner[0], 20.5f) && near(corner[1], 0) && near(corner[2], 20.5f));
  }
  {  // The preview: the level, one player in view in front of the camera.
    RenderFrame f = level_preview(box, 0, 1600, 900);
    CHECK(f.capsules.size() == 1 && f.boxes.size() == box.boxes.size() + 3);  // the level, a visor, a rifle, a jetpack
    CHECK(f.overlay.size() == 4 * 6 + 2 * 6);  // the crosshair's four ticks, the health bar and its back
    RenderFrame act = level_preview(box, 0, 1600, 900, true);
    // the rifle (two boxes and a flash), the tracer, and the other player's jet flame
    CHECK(act.boxes.size() == f.boxes.size() + 3 + 1 + 1);
    CHECK(act.overlay.size() == f.overlay.size() + 4 * 6);  // and the hit marker
    const auto& m = f.capsules[0].model;
    const auto c = f.view_proj * std::array<float, 4>{m.at(0, 3), m.at(1, 3) + 1.0f, m.at(2, 3), 1};
    CHECK(c[3] > 0 && std::fabs(c[0] / c[3]) < 0.2f && std::fabs(c[1] / c[3]) < 0.5f);
  }
  {  // Two GameClients against a server host: they join, see each other, and
     // walking forward moves the camera forward.
    nt::SimNetwork net(9);
    nt::LinkConditions cond;
    cond.delay = 15'000;
    net.set_default_conditions(cond);
    Token token;
    token.fill(3);
    ServerMatchConfig mc;
    mc.seats = 4;
    mc.token = token;
    nt::ServerConfig sc;
    sc.seed = 1;
    const auto server_addr = nt::Address::v4(10, 0, 0, 1, 7777);
    auto server_link = net.make_link(server_addr);
    ServerHost server(*server_link, box, mc, sc);
    auto la = net.make_link(nt::Address::v4(10, 0, 0, 2, 5000));
    auto lb = net.make_link(nt::Address::v4(10, 0, 0, 3, 5000));
    GameClient a(box, *la, server_addr, token), b(box, *lb, server_addr, token);
    CHECK(a.status().rfind("Connecting", 0) == 0);
    InputFrame idle;
    for (Micros now = 0; now < 1'500'000; now += 4000) {  // 250 frames a second
      net.advance(4000);
      server.update(now);
      a.update(now, idle);
      b.update(now, idle);
    }
    CHECK(a.status().rfind("Playing", 0) == 0);
    CHECK(!a.lost());
    RenderFrame f = a.frame(1600, 900);
    CHECK(f.capsules.size() == 1);                       // b, not a itself
    CHECK(f.boxes.size() == box.boxes.size() + 3 + 2 + 4);  // also the floating pickup
    const PlayerState& own = a.match().own();
    CHECK(near(f.eye[1], own.pos[1] + kEyeHeight, 0.01f));

    // Mouse: 100 points right turns right (yaw decreases), clamped pitch.
    const float yaw0 = a.yaw();
    InputFrame look;
    look.mouse_dx = 100;
    look.mouse_dy = -100000;  // far up: clamped
    a.update(1'500'000, look);
    CHECK(near(a.yaw(), yaw0 - 100 * GameClientConfig{}.sensitivity));
    CHECK(near(a.pitch(), 89.0f * kPi / 180.0f));

    // Walk forward for a second: the eye moves along the facing direction.
    const auto e0 = a.frame(800, 800).eye;
    InputFrame walk;
    walk.held[kKeyForward] = true;
    for (Micros now = 1'504'000; now < 2'500'000; now += 4000) {
      net.advance(4000);
      server.update(now);
      a.update(now, walk);
      b.update(now, idle);
    }
    const auto e1 = a.frame(800, 800).eye;
    const float dx = e1[0] - e0[0], dz = e1[2] - e0[2];
    const float moved = std::sqrt(dx * dx + dz * dz);
    CHECK(moved > 4.0f);
    // along -sin(yaw), -cos(yaw)
    CHECK(near(dx / moved, -std::sin(a.yaw()), 0.05f) && near(dz / moved, -std::cos(a.yaw()), 0.05f));
  }
  {  // Shooting through two GameClients on an open floor: a aims at b and
     // holds fire. a sees its own shots at once (tracer, flash, sound), then
     // hit markers when the server confirms; b is hurt (a red flash and a
     // sound), goes down (a dim screen and a countdown), and both see the
     // take-down in the feed.
    const Level open = must_parse(R"(format 1
name Test Duel
box 0 -50 0 6000 100 6000 0 0 0 808080
spawn 0 0 0 0
spawn 0 0 -1200 180
)");
    nt::SimNetwork net(5);
    nt::LinkConditions cond;
    cond.delay = 15'000;
    net.set_default_conditions(cond);
    Token token{};
    token.fill(4);
    ServerMatchConfig mc;
    mc.seats = 2;
    mc.token = token;
    mc.score_limit = 2;
    mc.end_steps = 2 * kStepsPerSecond;
    const auto server_addr = nt::Address::v4(10, 0, 0, 1, 7777);
    auto server_link = net.make_link(server_addr);
    ServerHost server(*server_link, open, mc);
    auto la = net.make_link(nt::Address::v4(10, 0, 0, 2, 5000));
    auto lb = net.make_link(nt::Address::v4(10, 0, 0, 3, 5000));
    GameClient a(open, *la, server_addr, token), b(open, *lb, server_addr, token);
    Micros now = 0;
    auto run = [&](Micros us, const InputFrame& fa, const InputFrame& fb) {
      for (const Micros end = now + us; now < end; now += 4000) {
        net.advance(4000);
        server.update(now);
        a.update(now, fa);
        b.update(now, fb);
      }
    };
    run(1'000'000, InputFrame{}, InputFrame{});
    CHECK(a.match().state() == ClientMatch::State::Playing && b.match().state() == ClientMatch::State::Playing);
    // a faces b (12 m away; which spawn each got depends on who joined first)
    // and aims at its chest.
    auto aim = [&] {
      const PlayerState me = a.match().own();
      const auto them = a.match().other(b.match().seat());
      CHECK(them.has_value());
      if (!them) return;
      const float dx = them->pos[0] - me.pos[0], dz = them->pos[2] - me.pos[2];
      const float dist = std::sqrt(dx * dx + dz * dz);
      CHECK(std::fabs(dist - 12.0f) < 0.1f);
      a.set_aim(std::atan2(-dx, -dz), std::atan2(them->pos[1] + 1.0f - (me.pos[1] + kEyeHeight), dist));
    };
    CHECK(a.match().phase() == MatchPhase::Playing);
    // Ten minutes, counted from b's arrival (rounded up).
    CHECK(a.hud().corner == "You 0 of 2, tied for the lead  |  10:00" ||
          a.hud().corner == "You 0 of 2, tied for the lead  |  9:59");
    aim();
    (void)a.take_sounds();
    (void)b.take_sounds();
    InputFrame fire;
    fire.fire = true;
    std::vector<SoundCue> sa, sb;
    bool tracer_seen = false, marker_seen = false, hurt_seen = false, down_seen = false;
    std::string centre_text;
    for (int i = 0; i < 100; ++i) {  // a second, in 10 ms frames
      run(10'000, fire, InputFrame{});
      for (auto& c : a.take_sounds()) sa.push_back(c);
      for (auto& c : b.take_sounds()) sb.push_back(c);
      const RenderFrame fa = a.frame(1600, 900);
      for (const auto& box : fa.boxes)
        if (box.glow == 1) tracer_seen = true;  // a tracer or the muzzle flash
      // The hit marker: four rectangles beyond the crosshair's eight (plus the health bar's two).
      if (fa.overlay.size() >= (4 + 4 + 2) * 6) marker_seen = true;
      const RenderFrame fb = b.frame(1600, 900);
      for (const auto& v : fb.overlay)
        if (v.r > 0.7f && v.g < 0.1f && v.a > 0.05f) hurt_seen = true;  // the red flash
      if (b.match().down()) {
        down_seen = true;
        centre_text = b.hud().centre;
      }
    }
    auto count = [](const std::vector<SoundCue>& v, Sound s) {
      return std::count_if(v.begin(), v.end(), [&](const SoundCue& c) { return c.sound == s; });
    };
    CHECK(tracer_seen && marker_seen && hurt_seen && down_seen);
    CHECK(count(sa, Sound::Shot) >= 5);
    CHECK(count(sa, Sound::Hit) + count(sa, Sound::HeadHit) >= 5);
    CHECK(count(sa, Sound::TakeDown) == 1);
    CHECK(count(sb, Sound::Hurt) >= 5 && count(sb, Sound::Down) == 1);
    CHECK(count(sb, Sound::Shot) >= 5);  // b hears a's shots...
    for (const auto& c : sb)
      if (c.sound == Sound::Shot) CHECK(c.volume < 0.9f && c.volume > 0.2f);  // ...from 12 m away
    const std::string a_name = seat_name(a.match().seat()), b_name = seat_name(b.match().seat());
    CHECK(centre_text.rfind("Taken down by " + a_name + ". Back in ", 0) == 0);
    CHECK(!a.hud().feed.empty() && a.hud().feed.back() == "You took down " + b_name);
    CHECK(!b.hud().feed.empty() && b.hud().feed.back() == a_name + " took you down");
    // Down: no crosshair or rifle for b, a dimmed screen; back after 3 s.
    run(3'200'000, InputFrame{}, InputFrame{});
    CHECK(!b.match().down() && b.match().health() == kMaxHealth && b.hud().centre.empty());
    auto back = b.take_sounds();
    CHECK(count(back, Sound::Back) == 1);
    // The score: one take-down. b sees it held on Tab.
    CHECK(a.hud().corner.rfind("You 1 of 2, leading", 0) == 0);
    CHECK(b.hud().corner.rfind("You 0  |  Leader 1 of 2", 0) == 0);
    CHECK(b.hud().board.empty());
    InputFrame tab;
    tab.scoreboard = true;
    run(20'000, InputFrame{}, tab);
    const Hud board = b.hud();
    CHECK(board.board.size() == 3);
    if (board.board.size() == 3) {
      CHECK(board.board[1].rfind(a_name + " ", 0) == 0);
      CHECK(board.board[2].rfind(b_name + " (you)", 0) == 0);
      CHECK(board.board[1].substr(board.board[1].size() - 21) == "         1          0");
    }
    // The second take-down ends the match: the end screen, and who won.
    aim();
    (void)a.take_sounds();
    (void)b.take_sounds();
    for (int i = 0; i < 100 && a.match().phase() != MatchPhase::Ended; ++i) run(10'000, fire, InputFrame{});
    run(100'000, InputFrame{}, InputFrame{});
    CHECK(a.match().phase() == MatchPhase::Ended && b.match().phase() == MatchPhase::Ended);
    CHECK(a.hud().centre.rfind("You win!\nNext match in ", 0) == 0);
    CHECK(b.hud().centre.rfind(a_name + " wins\nNext match in ", 0) == 0);
    CHECK(a.hud().board.size() == 3 && b.hud().board.size() == 3);  // shown without Tab
    CHECK(a.hud().corner.empty());
    CHECK(a.match().down() && b.match().down());  // everyone out of the world
    CHECK(count(a.take_sounds(), Sound::Won) == 1);
    CHECK(count(b.take_sounds(), Sound::Over) == 1);
    // Two seconds later, the next match: everyone back, the scores at zero.
    run(2'200'000, InputFrame{}, InputFrame{});
    CHECK(a.match().phase() == MatchPhase::Playing);
    CHECK(!a.match().down() && !b.match().down());
    CHECK(a.hud().corner.rfind("You 0 of 2, tied for the lead", 0) == 0);
    CHECK(a.hud().board.empty() && a.hud().centre.empty());
  }
  {  // Actual client inputs, HUD and flight through the simulated link.
    const auto arena = must_parse("format 1\nname Pad\nspawn 0 0 0 0\nplasma 0 0 -300\n"
                                  "box 0 -50 0 4000 100 4000 0 0 0 808080\n");
    nt::SimNetwork net(13);
    nt::LinkConditions cond;
    cond.delay = 15'000;
    cond.drop = 0.02;
    net.set_default_conditions(cond);
    auto addr = nt::Address::loopback_v4(7777);
    auto link = net.make_link(addr);
    auto peer = net.make_link(nt::Address::loopback_v4(5000));
    ServerHost server(*link, arena, ServerMatchConfig{});
    GameClient a(arena, *peer, addr, Token{});
    Micros now = 0;
    auto run = [&](int frames, const InputFrame& in) {
      for (int i = 0; i < frames; ++i) {
        net.advance(4000);
        server.update(now);
        a.update(now, in);
        now += 4000;
      }
    };
    run(250, {});
    CHECK(a.match().pickup());
    InputFrame walk;
    walk.held[kKeyForward] = true;
    run(175, walk);
    CHECK(!a.match().pickup() && a.hud().corner.find("[1 Rifle]") != std::string::npos);
    InputFrame select;
    select.select = Slot::Plasma;
    run(1, select);
    InputFrame fire;
    fire.fire = true;
    run(75, fire);
    CHECK(a.hud().corner.find("[2 Plasma]") != std::string::npos);
    CHECK(server.match().stats().plasma_shots == 1);
    auto bolts = a.match().bolts();
    CHECK(bolts.size() == 1 && bolts.front().pos[2] < -5);
    select.select = Slot::Rifle;
    run(1, select);
    run(550, {});
    CHECK(a.match().bolts().empty() && a.hud().corner.find("[1 Rifle]") != std::string::npos);
  }
  {  // The standings: most take-downs, then fewest times down; winners level.
    std::vector<SeatScore> rows(5);
    rows[0] = {true, false, 3, 2};
    rows[1] = {true, true, 5, 1};
    rows[2] = {false, false, 0, 0};
    rows[3] = {true, false, 5, 1};
    rows[4] = {true, false, 5, 3};
    CHECK((standings(rows) == std::vector<std::size_t>{1, 3, 4, 0}));
    CHECK((winners(rows) == std::vector<std::size_t>{1, 3}));
    CHECK(winners(std::vector<SeatScore>(3)).empty());
  }
  {  // The sounds: each made, not too long, never clipping, and the same every time.
    for (int i = 0; i < kSoundCount; ++i) {
      const auto s = synthesize(static_cast<Sound>(i));
      CHECK(!s.empty() && s.size() <= static_cast<std::size_t>(kSampleRate));
      float peak = 0;
      for (float v : s) peak = std::max(peak, std::fabs(v));
      CHECK(peak > 0.3f && peak <= 0.8f + 1e-6f);
      CHECK(std::fabs(s.back()) < 0.01f);  // faded out: no click at the end
      CHECK(synthesize(static_cast<Sound>(i)) == s);
    }
    CHECK(seat_name(0) == "Orange" && seat_name(1) == "Blue" && seat_name(9) == "Blue 2");
  }
  {  // A wrong token says so.
    nt::SimNetwork net(2);
    Token token, wrong;
    token.fill(1);
    wrong.fill(2);
    ServerMatchConfig mc;
    mc.token = token;
    const auto server_addr = nt::Address::v4(10, 0, 0, 1, 7777);
    auto server_link = net.make_link(server_addr);
    ServerHost server(*server_link, box, mc);
    auto la = net.make_link(nt::Address::v4(10, 0, 0, 2, 5000));
    GameClient a(box, *la, server_addr, wrong);
    for (Micros now = 0; now < 500'000; now += 4000) {
      net.advance(4000);
      server.update(now);
      a.update(now, InputFrame{});
    }
    CHECK(a.lost());
    CHECK(a.status() == "Not let in: wrong match token");
  }
  {  // Addresses: literal, bracketed v6, and bad input.
    CHECK(resolve_host_port("127.0.0.1:7777") && resolve_host_port("127.0.0.1:7777")->port == 7777);
    CHECK(resolve_host_port("[::1]:9"));
    CHECK(!resolve_host_port("127.0.0.1"));
    CHECK(!resolve_host_port("127.0.0.1:x"));
    CHECK(!resolve_host_port("127.0.0.1:70000"));
    CHECK(!resolve_host_port(":7777"));
  }
  return finish("client");
}
