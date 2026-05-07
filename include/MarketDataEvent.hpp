#pragma once

#include <cstdint>
#include <string>

struct MarketDataEvent {
  uint64_t ts_event;
  uint64_t ts_recv;
  int64_t price;
  uint64_t size;
  uint64_t order_id;
  uint32_t instrument_id;
  uint16_t publisher_id;
  char action;
  char side;
  uint8_t flags;
};

constexpr int64_t UNDEF_PRICE = INT64_MAX;
constexpr uint64_t UNDEF_TIMESTAMP = UINT64_MAX;

void processMarketDataEvent(const MarketDataEvent& event);
std::string formatPrice(int64_t fixed_price);
