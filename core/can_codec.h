#pragma once
#include <stddef.h>
#include <stdint.h>

namespace CanCodec {

// Raw pointers must include the actual DLC. For fixed arrays, the overloads
// below infer capacity. Reject the whole operation before touching the buffer.
inline bool fits(const uint8_t* data, size_t size, uint8_t start, uint8_t bits) {
  return data && size > 0 && size <= 8 && bits > 0 && bits <= 32 &&
         start + bits <= size * 8;
}

inline uint32_t getBitsLE(const uint8_t* data, size_t size, uint8_t start, uint8_t bits) {
  if (!fits(data, size, start, bits)) return 0;
  const unsigned first = start / 8;
  const unsigned last = (start + bits - 1) / 8;
  uint64_t raw = 0;
  for (unsigned i = first; i <= last; ++i)
    raw |= static_cast<uint64_t>(data[i]) << (8 * (i - first));
  return static_cast<uint32_t>((raw >> (start % 8)) & ((1ULL << bits) - 1));
}

inline int32_t getSignedBitsLE(const uint8_t* data, size_t size, uint8_t start, uint8_t bits) {
  if (!fits(data, size, start, bits)) return 0;
  const int64_t value = getBitsLE(data, size, start, bits);
  return static_cast<int32_t>(value >= (1LL << (bits - 1)) ? value - (1LL << bits) : value);
}

inline bool setBitsLE(uint8_t* data, size_t size, uint8_t start, uint8_t bits, uint32_t value) {
  if (!fits(data, size, start, bits)) return false;
  for (unsigned i = 0; i < bits; ++i) {
    unsigned pos = start + i;
    uint8_t mask = 1u << (pos % 8);
    uint8_t& slot = data[pos / 8];
    slot = (value & (1u << i)) ? (slot | mask) : (slot & ~mask);
  }
  return true;
}

// Motorola DBC start is the MSB, counting bit positions from the LSB of
// each byte. Convert to a contiguous MSB-first offset before checking bounds.
inline uint32_t getBitsBE(const uint8_t* data, size_t size, uint8_t start, uint8_t bits) {
  const uint8_t first = start ^ 7u;
  if (!fits(data, size, first, bits)) return 0;
  uint32_t value = 0;
  for (unsigned pos = first; pos < first + bits; ++pos)
    value = (value << 1) | ((data[pos / 8] >> (7 - pos % 8)) & 1u);
  return value;
}

inline bool setBitsBE(uint8_t* data, size_t size, uint8_t start, uint8_t bits, uint32_t value) {
  const uint8_t first = start ^ 7u;
  if (!fits(data, size, first, bits)) return false;
  for (unsigned i = 0; i < bits; ++i) {
    unsigned pos = first + i;
    uint8_t mask = 1u << (7 - pos % 8);
    uint8_t& slot = data[pos / 8];
    slot = (value & (1u << (bits - 1 - i))) ? (slot | mask) : (slot & ~mask);
  }
  return true;
}

template<size_t N>
inline uint32_t getBitsLE(const uint8_t (&d)[N], uint8_t start, uint8_t bits) {
  return getBitsLE(d, N, start, bits);
}
template<size_t N>
inline int32_t getSignedBitsLE(const uint8_t (&d)[N], uint8_t start, uint8_t bits) {
  return getSignedBitsLE(d, N, start, bits);
}
template<size_t N>
inline bool setBitsLE(uint8_t (&d)[N], uint8_t start, uint8_t bits, uint32_t value) {
  return setBitsLE(d, N, start, bits, value);
}
template<size_t N>
inline uint32_t getBitsBE(const uint8_t (&d)[N], uint8_t start, uint8_t bits) {
  return getBitsBE(d, N, start, bits);
}
template<size_t N>
inline bool setBitsBE(uint8_t (&d)[N], uint8_t start, uint8_t bits, uint32_t value) {
  return setBitsBE(d, N, start, bits, value);
}

// Standard additive CAN checksum: (ID_low + ID_high + sum(payload)) & 0xFF
inline uint8_t calcAdditiveChecksum(uint16_t canId, const uint8_t* bytes, uint8_t count) {
  uint32_t sum = (canId & 0xFFU) + ((canId >> 8) & 0xFFU);
  for (uint8_t i = 0; i < count; ++i) {
    sum += bytes[i];
  }
  return static_cast<uint8_t>(sum & 0xFFU);
}

// Sign 8-byte frame whose counter is at bits 52..55 (d[6] high nibble) or 48..51 (d[6] low nibble)
// and whose additive checksum is at d[7]
inline void signChecksumLastByte(uint16_t canId, uint8_t* frame, uint8_t len = 8) {
  if (len < 2) return;
  frame[len - 1] = calcAdditiveChecksum(canId, frame, len - 1);
}

// AUTOSAR E2E Profile 2 CRC-8H2F (poly = 0x2F, init = 0xFF, xorOut = 0xFF)
inline uint8_t calcCrc8H2F(const uint8_t* payload, size_t len, uint8_t dataId) {
  uint8_t crc = 0xFFU;
  for (size_t i = 0; i <= len; ++i) {
    uint8_t b = (i < len) ? payload[i] : dataId;
    crc ^= b;
    for (uint8_t bit = 0; bit < 8; ++bit) {
      if (crc & 0x80U) crc = static_cast<uint8_t>((crc << 1) ^ 0x2FU);
      else             crc = static_cast<uint8_t>(crc << 1);
    }
  }
  return static_cast<uint8_t>(crc ^ 0xFFU);
}

// Sign SCCM_leftStalk (0x249, 4 bytes): d[0]=CRC8, d[1]&0x0F=counter
inline void signLeftStalk249(uint8_t frame[4]) {
  uint8_t cnt    = frame[1] & 0x0FU;
  uint8_t dataId = static_cast<uint8_t>((157U + cnt * 22U) % 251U);
  frame[0]       = calcCrc8H2F(&frame[1], 3, dataId);
}

// Sign SCCM_rightStalk (0x229, 3 bytes): d[0]=CRC8, d[1]&0x0F=counter
inline void signRightStalk229(uint8_t frame[3]) {
  uint8_t cnt    = frame[1] & 0x0FU;
  uint8_t dataId = static_cast<uint8_t>((124U + cnt * 58U) % 251U);
  frame[0]       = calcCrc8H2F(&frame[1], 2, dataId);
}

} // namespace CanCodec
