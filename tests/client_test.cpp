// The client library: matrices, meshes, the level as boxes, and a GameClient
// playing against a real server host on netplay-kit's simulated network.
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
    RenderFrame f = level_preview(box, 0, 16.0f / 9.0f);
    CHECK(f.capsules.size() == 1 && f.boxes.size() == box.boxes.size() + 1);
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
    RenderFrame f = a.frame(16.0f / 9.0f);
    CHECK(f.capsules.size() == 1);                       // b, not a itself
    CHECK(f.boxes.size() == box.boxes.size() + 1);       // the level and b's visor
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
    const auto e0 = a.frame(1.0f).eye;
    InputFrame walk;
    walk.held[kKeyForward] = true;
    for (Micros now = 1'504'000; now < 2'500'000; now += 4000) {
      net.advance(4000);
      server.update(now);
      a.update(now, walk);
      b.update(now, idle);
    }
    const auto e1 = a.frame(1.0f).eye;
    const float dx = e1[0] - e0[0], dz = e1[2] - e0[2];
    const float moved = std::sqrt(dx * dx + dz * dz);
    CHECK(moved > 4.0f);
    // along -sin(yaw), -cos(yaw)
    CHECK(near(dx / moved, -std::sin(a.yaw()), 0.05f) && near(dz / moved, -std::cos(a.yaw()), 0.05f));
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
