#include "MarketDataEvent.hpp"

#include <cstdio>
#include <cstring>

// Write uint64 decimal to buf; return pointer past last digit.
static char* writeUint64(char* p, uint64_t v) {
  if (v == 0) { *p++ = '0'; return p; }
  char tmp[20];
  int n = 0;
  while (v) { tmp[n++] = '0' + (v % 10); v /= 10; }
  for (int i = n - 1; i >= 0; --i) *p++ = tmp[i];
  return p;
}

// Write exactly 9-digit zero-padded decimal to buf; return pointer past last digit.
static char* write9Digits(char* p, uint64_t v) {
  p[8] = '0' + (v % 10); v /= 10;
  p[7] = '0' + (v % 10); v /= 10;
  p[6] = '0' + (v % 10); v /= 10;
  p[5] = '0' + (v % 10); v /= 10;
  p[4] = '0' + (v % 10); v /= 10;
  p[3] = '0' + (v % 10); v /= 10;
  p[2] = '0' + (v % 10); v /= 10;
  p[1] = '0' + (v % 10); v /= 10;
  p[0] = '0' + (v % 10);
  return p + 9;
}

std::string formatPrice(int64_t fixed_price) {
  if (fixed_price == UNDEF_PRICE) return "UNDEF";

  char buf[32];
  char* p = buf;
  const bool negative = fixed_price < 0;
  uint64_t magnitude = negative ? static_cast<uint64_t>(-(fixed_price + 1)) + 1
                                : static_cast<uint64_t>(fixed_price);
  if (negative) *p++ = '-';
  p = writeUint64(p, magnitude / 1000000000ULL);
  *p++ = '.';
  p = write9Digits(p, magnitude % 1000000000ULL);
  return {buf, static_cast<std::size_t>(p - buf)};
}

void processMarketDataEvent(const MarketDataEvent& event) {
  // Single stack buffer — no heap allocation per event.
  char buf[128];
  char* p = buf;
  p = writeUint64(p, event.ts_event);   *p++ = ' ';
  p = writeUint64(p, event.order_id);   *p++ = ' ';
  *p++ = event.side;                    *p++ = ' ';
  if (event.price == UNDEF_PRICE) {
    memcpy(p, "UNDEF", 5); p += 5;
  } else {
    const bool neg = event.price < 0;
    uint64_t mag = neg ? static_cast<uint64_t>(-(event.price + 1)) + 1
                       : static_cast<uint64_t>(event.price);
    if (neg) *p++ = '-';
    p = writeUint64(p, mag / 1000000000ULL);
    *p++ = '.';
    p = write9Digits(p, mag % 1000000000ULL);
  }
  *p++ = ' ';
  p = writeUint64(p, event.size);       *p++ = ' ';
  *p++ = event.action;                  *p++ = '\n';
  fwrite(buf, 1, static_cast<std::size_t>(p - buf), stdout);
}
