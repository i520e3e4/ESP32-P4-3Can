#pragma once
#include <stdint.h>
#include <stddef.h>

namespace CanCodec {

// Extract unsigned little-endian (Intel @1+) DBC signal (up to 32 bits)
inline uint32_t getBitsLE(const uint8_t* data, uint8_t startBit, uint8_t bitLen) {
  if (bitLen == 0 || bitLen > 32) return 0;
  uint64_t raw = 0;
  for (int i = 7; i >= 0; --i) {
    raw = (raw << 8) | data[i];
  }
  uint64_t mask = (bitLen == 32) ? 0xFFFFFFFFULL : ((1ULL << bitLen) - 1ULL);
  return static_cast<uint32_t>((raw >> startBit) & mask);
}

// Extract signed little-endian (@1-) DBC signal
inline int32_t getSignedBitsLE(const uint8_t* data, uint8_t startBit, uint8_t bitLen) {
  uint32_t u = getBitsLE(data, startBit, bitLen);
  if (bitLen < 32 && (u & (1UL << (bitLen - 1)))) {
    u |= (~0UL << bitLen);
  }
  return static_cast<int32_t>(u);
}

// Write unsigned little-endian (Intel @1+) DBC signal into 8-byte buffer
inline void setBitsLE(uint8_t* data, uint8_t startBit, uint8_t bitLen, uint32_t value) {
  if (bitLen == 0 || bitLen > 32) return;
  uint64_t raw = 0;
  for (int i = 7; i >= 0; --i) {
    raw = (raw << 8) | data[i];
  }
  uint64_t mask = (bitLen == 32) ? 0xFFFFFFFFULL : ((1ULL << bitLen) - 1ULL);
  raw &= ~(mask << startBit);
  raw |= ((static_cast<uint64_t>(value) & mask) << startBit);
  for (int i = 0; i < 8; ++i) {
    data[i] = static_cast<uint8_t>((raw >> (i * 8)) & 0xFF);
  }
}

// Extract unsigned big-endian (Motorola @0+, startBit = MSB position) signal
inline uint32_t getBitsBE(const uint8_t* data, uint8_t startBit, uint8_t bitLen) {
  uint32_t out = 0;
  int byteIdx = startBit / 8;
  int bitIdx  = startBit % 8;
  for (uint8_t i = 0; i < bitLen; ++i) {
    out <<= 1;
    if (byteIdx >= 0 && byteIdx < 8) {
      out |= (data[byteIdx] >> bitIdx) & 0x01U;
    }
    if (--bitIdx < 0) {
      bitIdx = 7;
      ++byteIdx;
    }
  }
  return out;
}

// Write unsigned big-endian (Motorola @0+, startBit = MSB position) signal
inline void setBitsBE(uint8_t* data, uint8_t startBit, uint8_t bitLen, uint32_t value) {
  int byteIdx = startBit / 8;
  int bitIdx  = startBit % 8;
  for (int i = static_cast<int>(bitLen) - 1; i >= 0; --i) {
    if (byteIdx >= 0 && byteIdx < 8) {
      uint8_t bitVal = (value >> i) & 0x01U;
      if (bitVal) data[byteIdx] |= static_cast<uint8_t>(1U << bitIdx);
      else        data[byteIdx] &= static_cast<uint8_t>(~(1U << bitIdx));
    }
    if (--bitIdx < 0) {
      bitIdx = 7;
      ++byteIdx;
    }
  }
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
