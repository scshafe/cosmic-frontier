#include "cosmic_frontier/net/bits.hpp"

namespace cosmic_frontier::net {

void BitWriter::write(std::uint32_t value, int bits) {
  for (int i = 0; i < bits; ++i) {
    if (bits_ % 8 == 0) bytes_.push_back(0);
    if ((value >> i) & 1u) bytes_.back() = static_cast<std::uint8_t>(bytes_.back() | (1u << (bits_ % 8)));
    ++bits_;
  }
}

void BitWriter::write_varint(std::uint32_t value) {
  do {
    std::uint32_t group = value & 0x7f;
    value >>= 7;
    write(group | (value ? 0x80u : 0u), 8);
  } while (value);
}

std::vector<std::uint8_t>& BitWriter::finish() {
  bits_ = bytes_.size() * 8;
  return bytes_;
}

std::uint32_t BitReader::read(int bits) {
  if (!ok_ || static_cast<std::size_t>(bits) > remaining()) {
    ok_ = false;
    return 0;
  }
  std::uint32_t v = 0;
  for (int i = 0; i < bits; ++i, ++pos_)
    if ((data_[pos_ / 8] >> (pos_ % 8)) & 1u) v |= 1u << i;
  return v;
}

std::uint32_t BitReader::read_varint() {
  std::uint32_t v = 0;
  for (int shift = 0; shift < 35; shift += 7) {
    std::uint32_t group = read(8);
    if (!ok_) return 0;
    if (shift == 28 && (group & 0x70)) break;  // more than 32 bits
    v |= (group & 0x7f) << shift;
    if (!(group & 0x80)) return v;
  }
  ok_ = false;
  return 0;
}

}  // namespace cosmic_frontier::net
