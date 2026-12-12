#include "cosmic_frontier/client/math.hpp"

#include <cmath>

namespace cosmic_frontier::client {

Mat4 Mat4::identity() {
  Mat4 r;
  for (int i = 0; i < 4; ++i) r.at(i, i) = 1;
  return r;
}

Mat4 operator*(const Mat4& a, const Mat4& b) {
  Mat4 r;
  for (int c = 0; c < 4; ++c)
    for (int row = 0; row < 4; ++row) {
      float s = 0;
      for (int k = 0; k < 4; ++k) s += a.at(row, k) * b.at(k, c);
      r.at(row, c) = s;
    }
  return r;
}

std::array<float, 4> operator*(const Mat4& a, const std::array<float, 4>& v) {
  std::array<float, 4> r{};
  for (int row = 0; row < 4; ++row)
    for (int k = 0; k < 4; ++k) r[static_cast<std::size_t>(row)] += a.at(row, k) * v[static_cast<std::size_t>(k)];
  return r;
}

Mat4 translation(float x, float y, float z) {
  Mat4 r = Mat4::identity();
  r.at(0, 3) = x;
  r.at(1, 3) = y;
  r.at(2, 3) = z;
  return r;
}

Mat4 scaling(float x, float y, float z) {
  Mat4 r;
  r.at(0, 0) = x;
  r.at(1, 1) = y;
  r.at(2, 2) = z;
  r.at(3, 3) = 1;
  return r;
}

Mat4 rotation_x(float a) {
  Mat4 r = Mat4::identity();
  const float c = std::cos(a), s = std::sin(a);
  r.at(1, 1) = c;
  r.at(1, 2) = -s;
  r.at(2, 1) = s;
  r.at(2, 2) = c;
  return r;
}

Mat4 rotation_y(float a) {
  Mat4 r = Mat4::identity();
  const float c = std::cos(a), s = std::sin(a);
  r.at(0, 0) = c;
  r.at(0, 2) = s;
  r.at(2, 0) = -s;
  r.at(2, 2) = c;
  return r;
}

Mat4 rotation_z(float a) {
  Mat4 r = Mat4::identity();
  const float c = std::cos(a), s = std::sin(a);
  r.at(0, 0) = c;
  r.at(0, 1) = -s;
  r.at(1, 0) = s;
  r.at(1, 1) = c;
  return r;
}

Mat4 perspective(float fov_y, float aspect, float n, float f) {
  const float y = 1.0f / std::tan(fov_y * 0.5f);
  Mat4 r;
  r.at(0, 0) = y / aspect;
  r.at(1, 1) = y;
  r.at(2, 2) = f / (n - f);
  r.at(2, 3) = n * f / (n - f);
  r.at(3, 2) = -1;
  return r;
}

Mat4 view_matrix(const std::array<float, 3>& eye, float yaw, float pitch) {
  // The inverse of translate(eye) * rotate_y(yaw) * rotate_x(pitch).
  return rotation_x(-pitch) * rotation_y(-yaw) * translation(-eye[0], -eye[1], -eye[2]);
}

}  // namespace cosmic_frontier::client
