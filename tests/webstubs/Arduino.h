#pragma once
// Reuse the core test clock, mutex and C string helpers. The dashboard also
// needs Arduino's numeric String constructors and boolean reserve result.
#define String CoreStubString
#include "../stubs/Arduino.h"
#undef String
#include <type_traits>

#define PROGMEM
class String : public std::string {
public:
  using std::string::string;
  String(const std::string& s) : std::string(s) {}
  template<class T, std::enable_if_t<std::is_integral_v<T>, int> = 0>
  explicit String(T n) : std::string(std::to_string(n)) {}
  String(float n, unsigned digits) {
    char text[64];
    std::snprintf(text, sizeof(text), "%.*f", static_cast<int>(digits), static_cast<double>(n));
    assign(text);
  }
  bool reserve(size_t size) {
    std::string::reserve(size);
    return true;
  }
  bool endsWith(const char* suffix) const {
    const size_t n = std::strlen(suffix);
    return size() >= n && compare(size() - n, n, suffix) == 0;
  }
};

inline void delay(unsigned ms) { now_ms += ms; }
inline struct MockEsp {
  unsigned restarts = 0;
  void restart() { ++restarts; }
} ESP;
