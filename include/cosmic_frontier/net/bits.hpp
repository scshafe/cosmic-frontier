#pragma once

// Bit-packed writing and reading for network messages. Part of net/: knows
// nothing of this game (docs/design.md, decision 7).
//
// The reader never reads past its buffer: a read beyond the end returns 0
// and marks the reader failed, so a decoder checks ok() once at the end.

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace cosmic_frontier::net {

class BitWriter {
 public:
  // Writes the low `bits` bits of value (bits 0..32), least significant first.
  void write(std::uint32_t value, int bits);
  void write_bool(bool b) { write(b ? 1u : 0u, 1); }
  // 7 bits a group, a continuation bit each: 0..127 in 8 bits.
  void write_varint(std::uint32_t value);
  // Pads to a whole byte and returns the bytes.
  std::vector<std::uint8_t>& finish();
  std::size_t bit_count() const { return bits_; }

 private:
  std::vector<std::uint8_t> bytes_;
  std::size_t bits_ = 0;
};

class BitReader {
 public:
  explicit BitReader(std::span<const std::uint8_t> data) : data_(data) {}
  std::uint32_t read(int bits);
  bool read_bool() { return read(1) != 0; }
  // At most 5 groups; more is an error.
  std::uint32_t read_varint();
  bool ok() const { return ok_; }
  void fail() { ok_ = false; }
  // Bits left, counting padding.
  std::size_t remaining() const { return data_.size() * 8 - pos_; }

 private:
  std::span<const std::uint8_t> data_;
  std::size_t pos_ = 0;
  bool ok_ = true;
};

// Signed values in `bits` bits as two's complement, and back.
inline std::uint32_t to_bits(std::int32_t v, int bits) {
  return static_cast<std::uint32_t>(v) & (bits == 32 ? 0xffffffffu : ((1u << bits) - 1));
}
inline std::int32_t from_bits(std::uint32_t u, int bits) {
  if (bits == 32) return static_cast<std::int32_t>(u);
  const std::uint32_t sign = 1u << (bits - 1);
  return static_cast<std::int32_t>((u ^ sign)) - static_cast<std::int32_t>(sign);
}

}  // namespace cosmic_frontier::net
