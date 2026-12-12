#pragma once

// Small float matrix maths for the renderer: column-major 4x4 matrices (as
// Metal's float4x4), right-handed, Y up, camera looking down -Z.

#include <array>

namespace cosmic_frontier::client {

struct Mat4 {
  std::array<float, 16> m{};  // column-major: m[col * 4 + row]
  float& at(int row, int col) { return m[col * 4 + row]; }
  float at(int row, int col) const { return m[col * 4 + row]; }
  static Mat4 identity();
};

Mat4 operator*(const Mat4& a, const Mat4& b);
std::array<float, 4> operator*(const Mat4& a, const std::array<float, 4>& v);

Mat4 translation(float x, float y, float z);
Mat4 scaling(float x, float y, float z);
Mat4 rotation_x(float radians);
Mat4 rotation_y(float radians);
Mat4 rotation_z(float radians);

// Perspective for Metal's clip space (depth 0 at near, 1 at far).
Mat4 perspective(float fov_y_radians, float aspect, float near_z, float far_z);

// The view matrix of a camera at eye, turned by yaw about Y (0 looks along
// -Z, positive turns left) and then pitch about X (positive looks up).
Mat4 view_matrix(const std::array<float, 3>& eye, float yaw, float pitch);

}  // namespace cosmic_frontier::client
