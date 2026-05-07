#include "MarketDataEvent.hpp"

#include <iomanip>
#include <iostream>
#include <sstream>

std::string formatPrice(int64_t fixed_price) {
  if (fixed_price == UNDEF_PRICE) {
    return "UNDEF";
  }

  const bool negative = fixed_price < 0;
  uint64_t magnitude = negative ? static_cast<uint64_t>(-(fixed_price + 1)) + 1
                                : static_cast<uint64_t>(fixed_price);
  const uint64_t whole = magnitude / 1000000000ULL;
  const uint64_t frac = magnitude % 1000000000ULL;

  std::ostringstream out;
  if (negative) {
    out << '-';
  }
  out << whole << '.' << std::setw(9) << std::setfill('0') << frac;
  return out.str();
}

void processMarketDataEvent(const MarketDataEvent& event) {
  std::cout << event.ts_event << ' ' << event.order_id << ' ' << event.side
            << ' ' << formatPrice(event.price) << ' ' << event.size << ' '
            << event.action << '\n';
}
