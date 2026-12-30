#pragma once
#include <Arduino.h>
#include <esp_partition.h>
#include "board_config.h"
#include "runtime.h"

enum DiagEventType : uint8_t {
  DIAG_BOOT       = 1,
  DIAG_AP_CHANGE  = 2,
  DIAG_ALC_CHANGE = 3,
  DIAG_TURN       = 4,
  DIAG_293_TX     = 5,
  DIAG_RESUME     = 6,
  DIAG_BLINKER    = 7,
  DIAG_BUS_EVENT  = 8
};

struct __attribute__((packed)) DiagEvent {
  uint32_t upSec;      // uptime seconds
  uint16_t upMs;       // 0..999 ms
  uint8_t  type;       // DiagEventType
  uint8_t  detail;     // event-specific subcode
  uint8_t  apState;    // 0x399 apState
  uint8_t  alcState;   // 0x399 alcState (0..31)
  uint8_t  turn;       // 0=off, 1=L, 2=R
  uint8_t  flags;      // bits 0..3: handsOnState, bit 4: apValid, bit 5: anyMismatch, bit 6: busAutoMap, bit 7: brakeApplied
  int16_t  speed10;    // speedKph * 10 (-32768 = invalid)
  int16_t  torque100;  // driverTorqueNm * 100 (-32768 = invalid)
  uint8_t  raw0;       // extra byte 0
  uint8_t  raw1;       // extra byte 1
  uint16_t seq;        // rolling sequence number
};
static_assert(sizeof(DiagEvent) == 20, "DiagEvent must be 20 bytes");

static constexpr uint16_t DIAG_CAPACITY = 500;
static constexpr uint32_t DIAG_MAGIC    = 0x5034444CUL; // "P4DL"
static constexpr size_t   DIAG_SLOT_SZ  = 0x4000;       // 16 KB (4 flash sectors) per A/B slot

struct __attribute__((packed)) DiagDiskBlob {
  uint32_t  magic;
  uint32_t  gen;
  uint16_t  count;
  uint16_t  reserved;
  uint32_t  crc32;
  DiagEvent events[DIAG_CAPACITY];
};
static_assert(sizeof(DiagDiskBlob) <= DIAG_SLOT_SZ, "DiagDiskBlob must fit in 16KB slot");

class DiagLog {
public:
  // Fast (<1 us) RAM-only append; safe to call from Core 1 CAN task under RuntimeLock.
  void pushRaw(uint8_t type, uint8_t detail, uint8_t apState, uint8_t alcState,
               uint8_t turn, uint8_t handsOn, bool apValid, bool anyMis,
               bool autoMap, bool brake, bool spdValid, float spdKph,
               bool trqValid, float trqNm, uint8_t raw0, uint8_t raw1, uint32_t nowMs) {
    DiagEvent e = {};
    e.upSec     = nowMs / 1000UL;
    e.upMs      = static_cast<uint16_t>(nowMs % 1000UL);
    e.type      = type;
    e.detail    = detail;
    e.apState   = apState;
    e.alcState  = alcState;
    e.turn      = turn;
    e.flags     = static_cast<uint8_t>((handsOn & 0x0FU) |
                                       (apValid ? 0x10U : 0U) |
                                       (anyMis  ? 0x20U : 0U) |
                                       (autoMap ? 0x40U : 0U) |
                                       (brake   ? 0x80U : 0U));
    e.speed10   = spdValid ? static_cast<int16_t>(constrain(static_cast<int32_t>(lroundf(spdKph * 10.0f)), -30000, 30000)) : INT16_MIN;
    e.torque100 = trqValid ? static_cast<int16_t>(constrain(static_cast<int32_t>(lroundf(trqNm * 100.0f)), -30000, 30000)) : INT16_MIN;
    e.raw0      = raw0;
    e.raw1      = raw1;
    e.seq       = ++_seq;

    _ring[_head] = e;
    _head = static_cast<uint16_t>((_head + 1U) % DIAG_CAPACITY);
    if (_count < DIAG_CAPACITY) ++_count;
    if (type != DIAG_BOOT) {
      _dirty = true;
      ++_sessionEvents;
    }
  }

  // Lazy-load historical A/B flash log on Core 0 (never called during setup() -> 0 ms boot impact).
  void ensureLoaded() {
    if (_loaded) return;
    _loaded = true;
    const esp_partition_t* part = findPartition();
    if (!part) return;

    uint32_t genA = 0, genB = 0;
    const bool hdrA = peekSlotGen(part, 0, genA);
    const bool hdrB = peekSlotGen(part, DIAG_SLOT_SZ, genB);
    uint8_t firstSlot = 0, secondSlot = 1;
    if (hdrB && (!hdrA || genB >= genA)) { firstSlot = 1; secondSlot = 0; }

    bool ok = false;
    if (readSlot(part, static_cast<size_t>(firstSlot) * DIAG_SLOT_SZ, _ioBlob)) {
      _activeSlot = firstSlot;
      ok = true;
    } else if (readSlot(part, static_cast<size_t>(secondSlot) * DIAG_SLOT_SZ, _ioBlob)) {
      _activeSlot = secondSlot;
      ok = true;
    }
    if (!ok) return;
    _diskGen = _ioBlob.gen;
    if (_ioBlob.count == 0) return;

    // Merge: [old flash events] + [boot divider] + [new RAM events since boot], capped to newest 500
    RuntimeLock lock;
    const uint16_t oldCnt = min<uint16_t>(_ioBlob.count, DIAG_CAPACITY);
    const uint16_t newCnt = _count;
    const bool addSep = (newCnt > 0);
    const uint32_t total = static_cast<uint32_t>(oldCnt) + (addSep ? 1U : 0U) + newCnt;
    uint32_t skip = (total > DIAG_CAPACITY) ? (total - DIAG_CAPACITY) : 0U;

    // Stage new RAM events to the tail of a tiny temp? Even simpler: shift/copy using _ioBlob in-place
    // by first copying new RAM events to stack? No, newCnt <= 500; copy old->ring if newCnt==0, else merge.
    if (newCnt == 0) {
      memcpy(_ring, _ioBlob.events, oldCnt * sizeof(DiagEvent));
      _count = oldCnt;
      _head  = static_cast<uint16_t>(oldCnt % DIAG_CAPACITY);
      return;
    }

    // Build merged chronologically in _ring via a temporary copy of new RAM events in unused tail or swap
    // Allocate a transient heap buffer ONLY if newCnt > 0 (runs once per boot, freed immediately)
    DiagEvent* tmpNew = static_cast<DiagEvent*>(malloc(static_cast<size_t>(newCnt) * sizeof(DiagEvent)));
    if (!tmpNew) return;
    const uint16_t startIdx = (_count < DIAG_CAPACITY) ? 0 : _head;
    for (uint16_t i = 0; i < newCnt; ++i) {
      tmpNew[i] = _ring[(startIdx + i) % DIAG_CAPACITY];
    }

    uint16_t out = 0;
    for (uint16_t i = 0; i < oldCnt; ++i) {
      if (skip) { --skip; continue; }
      if (out < DIAG_CAPACITY) _ring[out++] = _ioBlob.events[i];
    }
    if (addSep) {
      if (skip) {
        --skip;
      } else if (out < DIAG_CAPACITY) {
        DiagEvent sep = {};
        sep.type = DIAG_BOOT;
        _ring[out++] = sep;
      }
    }
    for (uint16_t i = 0; i < newCnt; ++i) {
      if (skip) { --skip; continue; }
      if (out < DIAG_CAPACITY) _ring[out++] = tmpNew[i];
    }
    free(tmpNew);
    _count = out;
    _head  = static_cast<uint16_t>(out % DIAG_CAPACITY);
  }

  // Called periodically from loop() on Core 0.
  // Lazily loads history 15s after boot; flushes atomically to alternate A/B slot in Park (60s debounce).
  void tickPersist(uint32_t nowMs, bool inPark) {
    if (!_loaded && nowMs >= 15000UL) {
      ensureLoaded();
    }
    if (!_loaded || !_dirty || !inPark || _sessionEvents == 0) return;
    if (_lastFlushMs != 0 && (nowMs - _lastFlushMs) < 60000UL) return;
    flushToFlash(nowMs);
  }

  bool clearAll() {
    {
      RuntimeLock lock;
      _head          = 0;
      _count         = 0;
      _dirty         = false;
      _sessionEvents = 0;
      _loaded        = true;
    }
    const esp_partition_t* part = findPartition();
    if (!part) return true;
    bool ok0 = esp_partition_erase_range(part, 0, DIAG_SLOT_SZ) == ESP_OK;
    bool ok1 = esp_partition_erase_range(part, DIAG_SLOT_SZ, DIAG_SLOT_SZ) == ESP_OK;
    _diskGen = 0;
    return ok0 && ok1;
  }

  uint16_t totalCount() const { return _count; }

  // Format up to maxLines most recent events into readable plain text (called on Core 0 HTTP handler).
  void formatText(String& out, uint16_t maxLines) {
    ensureLoaded();
    uint16_t cnt = 0;
    {
      RuntimeLock lock;
      cnt = _count;
      const uint16_t startIdx = (cnt < DIAG_CAPACITY) ? 0 : _head;
      for (uint16_t i = 0; i < cnt; ++i) {
        _ioBlob.events[i] = _ring[(startIdx + i) % DIAG_CAPACITY];
      }
    }
    if (cnt == 0) {
      out = "# 暂无行车辅助诊断日志（共 0 / 500 条）\n";
      return;
    }
    const uint16_t show = (maxLines == 0 || maxLines >= cnt) ? cnt : maxLines;
    const uint16_t from = static_cast<uint16_t>(cnt - show);
    out.reserve(static_cast<size_t>(show) * 78U + 96U);
    char line[128];
    snprintf(line, sizeof(line), "# ESP32-P4-3Can 诊断日志 (%u / %u 条，最多保留 %u 条)\n",
             show, cnt, DIAG_CAPACITY);
    out += line;

    for (uint16_t i = from; i < cnt; ++i) {
      const DiagEvent& e = _ioBlob.events[i];
      if (e.type == DIAG_BOOT) {
        out += "---------- 新上电会话 ----------\n";
        continue;
      }
      const uint32_t hh = (e.upSec / 3600UL) % 100UL;
      const uint32_t mm = (e.upSec / 60UL) % 60UL;
      const uint32_t ss = e.upSec % 60UL;
      const char* turnStr = (e.turn == 1) ? "L" : ((e.turn == 2) ? "R" : "-");
      const uint8_t ho = e.flags & 0x0FU;
      const bool brk = (e.flags & 0x80U) != 0;
      const bool mis = (e.flags & 0x20U) != 0;
      char spdBuf[12], trqBuf[12];
      if (e.speed10 == INT16_MIN) strcpy(spdBuf, "--");
      else snprintf(spdBuf, sizeof(spdBuf), "%.1f", e.speed10 * 0.1f);
      if (e.torque100 == INT16_MIN) strcpy(trqBuf, "--");
      else snprintf(trqBuf, sizeof(trqBuf), "%+.2f", e.torque100 * 0.01f);

      char desc[48];
      switch (e.type) {
        case DIAG_AP_CHANGE:
          snprintf(desc, sizeof(desc), "AP %u->%u G=%u", e.detail, e.apState, e.raw1);
          break;
        case DIAG_ALC_CHANGE:
          snprintf(desc, sizeof(desc), "ALC %u->%u P=%u B=%u", e.detail, e.alcState, e.raw0, e.raw1);
          break;
        case DIAG_TURN:
          snprintf(desc, sizeof(desc), "TURN %u->%u M=%u", e.detail, e.turn, e.raw0);
          break;
        case DIAG_293_TX: {
          static const char* k293[] = {"OK", "TX_FAIL", "REINF_FAIL", "LOCKED"};
          const char* st = (e.detail < 4) ? k293[e.detail] : "?";
          snprintf(desc, sizeof(desc), "293 %s d3=%02X R=%u", st, e.raw0, e.raw1);
          break;
        }
        case DIAG_RESUME: {
          static const char* kRes[] = {"?", "ARM", "FIRE", "ABRT_BRK", "ABRT_SPD", "TIMEOUT", "ABRT_GEAR"};
          const char* st = (e.detail < 7) ? kRes[e.detail] : "?";
          snprintf(desc, sizeof(desc), "RESUME %s", st);
          break;
        }
        case DIAG_BLINKER:
          snprintf(desc, sizeof(desc), "NOA_BLK dir=%u P=%u B=%u", e.detail, e.raw0, e.raw1);
          break;
        case DIAG_BUS_EVENT: {
          static const char* kBus[] = {"?", "SWAP", "CONFLICT", "BUS_OFF", "AUTO_BIND"};
          const char* st = (e.detail < 5) ? kBus[e.detail] : "?";
          snprintf(desc, sizeof(desc), "BUS %s %u->%u", st, e.raw0, e.raw1);
          break;
        }
        default:
          snprintf(desc, sizeof(desc), "EV%u(%u)", e.type, e.detail);
          break;
      }
      snprintf(line, sizeof(line), "[%02lu:%02lu:%02lu.%03u] %-20s | AP=%u ALC=%u T=%s SPD=%s TRQ=%s HO=%u%s%s\n",
               static_cast<unsigned long>(hh), static_cast<unsigned long>(mm), static_cast<unsigned long>(ss),
               static_cast<unsigned>(e.upMs), desc, e.apState, e.alcState, turnStr,
               spdBuf, trqBuf, ho, brk ? " BRK" : "", mis ? " MIS" : "");
      out += line;
    }
  }

private:
  DiagEvent    _ring[DIAG_CAPACITY] = {};
  DiagDiskBlob _ioBlob = {}; // Shared Core-0-only I/O & formatting scratch buffer
  uint16_t  _head          = 0;
  uint16_t  _count         = 0;
  uint16_t  _seq           = 0;
  uint32_t  _sessionEvents = 0;
  uint32_t  _lastFlushMs   = 0;
  uint32_t  _diskGen       = 0;
  uint8_t   _activeSlot    = 0;
  bool      _loaded        = false;
  bool      _dirty         = false;

  static const esp_partition_t* findPartition() {
    const esp_partition_t* p = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_FAT, nullptr);
    if (!p || p->size < DIAG_SLOT_SZ * 2U) return nullptr;
    return p;
  }

  static bool peekSlotGen(const esp_partition_t* part, size_t offset, uint32_t& genOut) {
    uint32_t hdr[3] = {};
    if (esp_partition_read(part, offset, hdr, sizeof(hdr)) != ESP_OK) return false;
    uint16_t cnt = static_cast<uint16_t>(hdr[2] & 0xFFFFU);
    if (hdr[0] != DIAG_MAGIC || cnt > DIAG_CAPACITY) return false;
    genOut = hdr[1];
    return true;
  }

  static uint32_t blobCrc(const DiagDiskBlob& b) {
    uint32_t crc = 0xFFFFFFFFUL;
    auto feed = [&](const void* ptr, size_t n) {
      const uint8_t* p = static_cast<const uint8_t*>(ptr);
      for (size_t i = 0; i < n; ++i) {
        crc ^= p[i];
        for (uint8_t k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320UL & (-(crc & 1UL)));
      }
    };
    feed(&b.gen, sizeof(b.gen));
    feed(&b.count, sizeof(b.count));
    feed(&b.reserved, sizeof(b.reserved));
    if (b.count > 0) feed(b.events, static_cast<size_t>(b.count) * sizeof(DiagEvent));
    return ~crc;
  }

  static bool readSlot(const esp_partition_t* part, size_t offset, DiagDiskBlob& out) {
    if (esp_partition_read(part, offset, &out, 16) != ESP_OK) return false;
    if (out.magic != DIAG_MAGIC || out.count > DIAG_CAPACITY) return false;
    if (out.count > 0) {
      const size_t evBytes = static_cast<size_t>(out.count) * sizeof(DiagEvent);
      if (esp_partition_read(part, offset + 16, out.events, evBytes) != ESP_OK) return false;
    }
    return out.crc32 == blobCrc(out);
  }

  void flushToFlash(uint32_t nowMs) {
    const esp_partition_t* part = findPartition();
    if (!part) return;
    memset(&_ioBlob, 0, sizeof(_ioBlob));
    {
      RuntimeLock lock;
      _ioBlob.magic = DIAG_MAGIC;
      _ioBlob.gen   = _diskGen + 1U;
      _ioBlob.count = _count;
      const uint16_t startIdx = (_count < DIAG_CAPACITY) ? 0 : _head;
      for (uint16_t i = 0; i < _count; ++i) {
        _ioBlob.events[i] = _ring[(startIdx + i) % DIAG_CAPACITY];
      }
      _dirty = false;
    }
    _ioBlob.crc32 = blobCrc(_ioBlob);
    const uint8_t nextSlot = (_activeSlot == 0) ? 1 : 0;
    const size_t offset = static_cast<size_t>(nextSlot) * DIAG_SLOT_SZ;
    const size_t writeLen = 16U + static_cast<size_t>(_ioBlob.count) * sizeof(DiagEvent);
    if (esp_partition_erase_range(part, offset, DIAG_SLOT_SZ) == ESP_OK &&
        esp_partition_write(part, offset, &_ioBlob, writeLen) == ESP_OK) {
      _activeSlot  = nextSlot;
      _diskGen     = _ioBlob.gen;
      _lastFlushMs = nowMs;
    } else {
      RuntimeLock lock;
      _dirty = true;
    }
  }
};

extern DiagLog gDiag;
