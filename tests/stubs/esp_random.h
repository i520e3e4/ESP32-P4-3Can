#pragma once
#include <cstring>
// Deterministic setup credential for host checks only.
inline void esp_fill_random(void* dst, size_t len) { memset(dst, 7, len); }
