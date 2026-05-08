#include "NdjsonReader.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

// ─── zero-allocation JSON scanner ────────────────────────────────────────────
//
// Operates entirely on the raw line buffer; no heap allocations, no copies.
// Handles the full Databento MBO NDJSON schema.

namespace {

// ── helpers ──────────────────────────────────────────────────────────────────

// Days since 1970-01-01 for a civil calendar date (Hinnant algorithm).
static int64_t daysFromCivil(int y, int m, int d) noexcept {
  y -= (m <= 2);
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153u * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2u) / 5u
                       + static_cast<unsigned>(d) - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  return static_cast<int64_t>(era) * 146097LL + static_cast<int64_t>(doe) - 719468LL;
}

static inline int p2(const char* c) noexcept {
  return (c[0] - '0') * 10 + (c[1] - '0');
}
static inline int p4(const char* c) noexcept {
  return (c[0] - '0') * 1000 + (c[1] - '0') * 100 + (c[2] - '0') * 10 + (c[3] - '0');
}

// ── Scanner ───────────────────────────────────────────────────────────────────

struct Scanner {
  const char* p;
  const char* end;

  void skipWs() noexcept {
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r'))
      ++p;
  }

  // Consume a quoted string starting at *p=='"'.
  // Sets [out_s, out_e) to the content (interior, no quotes).
  // Advances p past the closing '"'.
  bool readStr(const char*& out_s, const char*& out_e) noexcept {
    if (p >= end || *p != '"') return false;
    ++p;
    out_s = p;
    while (p < end) {
      if (*p == '\\') { p += 2; continue; }
      if (*p == '"') { out_e = p++; return true; }
      ++p;
    }
    return false;
  }

  // Skip any JSON value; advances p past it.
  bool skipVal() noexcept {
    skipWs();
    if (p >= end) return false;
    switch (*p) {
      case '"': {
        const char *s, *e;
        return readStr(s, e);
      }
      case '{': case '[': {
        const char open = *p, close = (open == '{') ? '}' : ']';
        ++p;
        int depth = 1;
        while (p < end && depth > 0) {
          if (*p == '"') {
            ++p;
            while (p < end && *p != '"') {
              if (*p == '\\') ++p;
              ++p;
            }
            if (p < end) ++p;
          } else {
            if (*p == open) ++depth;
            else if (*p == close) --depth;
            ++p;
          }
        }
        return depth == 0;
      }
      case 'n': p += 4; return true;  // null
      case 't': p += 4; return true;  // true
      case 'f': p += 5; return true;  // false
      default: {
        while (p < end &&
               (*p == '-' || *p == '+' || (*p >= '0' && *p <= '9') ||
                *p == '.' || *p == 'e' || *p == 'E'))
          ++p;
        return true;
      }
    }
  }
};

// ── value parsers that advance p ─────────────────────────────────────────────

// Parse an unsigned integer, optionally quoted. Advances p past the value.
static bool scanUint(const char*& p, const char* end, uint64_t& out) noexcept {
  while (p < end && (*p == ' ' || *p == '\t')) ++p;
  if (p >= end) return false;
  const bool quoted = (*p == '"');
  if (quoted) ++p;
  const char* start = p;
  while (p < end && *p >= '0' && *p <= '9') ++p;
  if (p == start) return false;
  auto r = std::from_chars(start, p, out);
  if (r.ec != std::errc{} || r.ptr != p) return false;
  if (quoted) {
    if (p >= end || *p != '"') return false;
    ++p;
  }
  return true;
}

// Parse a fixed-precision price (null, "decimal", or raw integer). Advances p.
static bool scanPrice(const char*& p, const char* end, int64_t& out) noexcept {
  while (p < end && (*p == ' ' || *p == '\t')) ++p;
  if (p >= end) return false;

  if (p + 4 <= end && std::memcmp(p, "null", 4) == 0) {
    out = UNDEF_PRICE;
    p += 4;
    return true;
  }

  if (*p == '"') {
    ++p;
    bool neg = (p < end && *p == '-');
    if (neg) ++p;
    uint64_t whole = 0;
    while (p < end && *p >= '0' && *p <= '9')
      whole = whole * 10 + static_cast<uint64_t>(*p++ - '0');
    uint64_t frac = 0;
    uint64_t scale = 100000000ULL;
    if (p < end && *p == '.') {
      ++p;
      while (p < end && *p >= '0' && *p <= '9' && scale > 0) {
        frac += static_cast<uint64_t>(*p++ - '0') * scale;
        scale /= 10;
      }
      while (p < end && *p >= '0' && *p <= '9') ++p;
    }
    if (p >= end || *p != '"') return false;
    ++p;
    const uint64_t mag = whole * 1000000000ULL + frac;
    if (mag > static_cast<uint64_t>(INT64_MAX)) return false;
    out = neg ? -static_cast<int64_t>(mag) : static_cast<int64_t>(mag);
    return true;
  }

  // Raw integer (already in fixed-precision)
  bool neg = (p < end && *p == '-');
  if (neg) ++p;
  const char* start = p;
  while (p < end && *p >= '0' && *p <= '9') ++p;
  if (p == start) return false;
  uint64_t mag = 0;
  auto r = std::from_chars(start, p, mag);
  if (r.ec != std::errc{} || r.ptr != p) return false;
  if (mag > static_cast<uint64_t>(INT64_MAX)) return false;
  out = neg ? -static_cast<int64_t>(mag) : static_cast<int64_t>(mag);
  return true;
}

// Parse a UTC timestamp (null, "YYYY-MM-DDThh:mm:ss[.nnnnnnnnn]Z", or raw ns).
// Advances p past the value.
static bool scanTimestamp(const char*& p, const char* end, uint64_t& out) noexcept {
  while (p < end && (*p == ' ' || *p == '\t')) ++p;
  if (p >= end) return false;

  if (p + 4 <= end && std::memcmp(p, "null", 4) == 0) {
    out = UNDEF_TIMESTAMP;
    p += 4;
    return true;
  }

  if (*p == '"') {
    ++p;
    // Distinguish ISO 8601 from a quoted integer
    if (p + 4 < end && p[4] == '-') {
      // ISO 8601: YYYY-MM-DDThh:mm:ss...Z
      if (p + 19 > end) return false;
      if (p[4] != '-' || p[7] != '-' || p[10] != 'T' ||
          p[13] != ':' || p[16] != ':')
        return false;
      const int yr = p4(p), mo = p2(p + 5), da = p2(p + 8);
      const int hr = p2(p + 11), mi = p2(p + 14), sc = p2(p + 17);
      p += 19;
      uint64_t ns = 0;
      uint64_t scale = 100000000ULL;
      if (p < end && *p == '.') {
        ++p;
        while (p < end && *p >= '0' && *p <= '9' && scale > 0) {
          ns += static_cast<uint64_t>(*p++ - '0') * scale;
          scale /= 10;
        }
        while (p < end && *p >= '0' && *p <= '9') ++p;
      }
      if (p >= end || *p != 'Z') return false;
      ++p;
      if (p >= end || *p != '"') return false;
      ++p;
      const int64_t days = daysFromCivil(yr, mo, da);
      const uint64_t secs =
          static_cast<uint64_t>(days) * 86400ULL +
          static_cast<uint64_t>(hr) * 3600ULL +
          static_cast<uint64_t>(mi) * 60ULL +
          static_cast<uint64_t>(sc);
      out = secs * 1000000000ULL + ns;
      return true;
    }
    // Quoted integer
    const char* start = p;
    while (p < end && *p >= '0' && *p <= '9') ++p;
    if (p == start) return false;
    auto r = std::from_chars(start, p, out);
    if (r.ec != std::errc{} || r.ptr != p) return false;
    if (p >= end || *p != '"') return false;
    ++p;
    return true;
  }

  // Raw unsigned integer (nanoseconds since epoch)
  const char* start = p;
  while (p < end && *p >= '0' && *p <= '9') ++p;
  if (p == start) return false;
  auto r = std::from_chars(start, p, out);
  return r.ec == std::errc{} && r.ptr == p;
}

// ── main event parser ─────────────────────────────────────────────────────────

// Parse the nested "hd" object directly into event.
// sc.p must be at the opening '{'.
static bool parseHd(Scanner& sc, MarketDataEvent& ev) noexcept {
  if (sc.p >= sc.end || *sc.p != '{') return false;
  ++sc.p;
  sc.skipWs();

  bool ok_event = false, ok_pub = false, ok_inst = false;

  while (sc.p < sc.end && *sc.p != '}') {
    const char *ks, *ke;
    if (!sc.readStr(ks, ke)) return false;
    sc.skipWs();
    if (sc.p >= sc.end || *sc.p != ':') return false;
    ++sc.p;
    sc.skipWs();

    const std::size_t klen = static_cast<std::size_t>(ke - ks);

    if (klen == 8 && std::memcmp(ks, "ts_event", 8) == 0) {
      if (!scanTimestamp(sc.p, sc.end, ev.ts_event)) return false;
      ok_event = true;
    } else if (klen == 12 && std::memcmp(ks, "publisher_id", 12) == 0) {
      uint64_t v;
      if (!scanUint(sc.p, sc.end, v)) return false;
      ev.publisher_id = static_cast<uint16_t>(v);
      ok_pub = true;
    } else if (klen == 13 && std::memcmp(ks, "instrument_id", 13) == 0) {
      uint64_t v;
      if (!scanUint(sc.p, sc.end, v)) return false;
      ev.instrument_id = static_cast<uint32_t>(v);
      ok_inst = true;
    } else {
      if (!sc.skipVal()) return false;
    }

    sc.skipWs();
    if (sc.p < sc.end && *sc.p == ',') { ++sc.p; sc.skipWs(); }
  }

  if (sc.p < sc.end) ++sc.p;  // closing '}'
  return ok_event && ok_pub && ok_inst;
}

}  // namespace

// ── public API ────────────────────────────────────────────────────────────────

NdjsonEventReader::NdjsonEventReader(const std::filesystem::path& path)
    : path_(path), input_(path) {
  if (!input_) {
    throw std::runtime_error("failed to open NDJSON file: " + path.string());
  }
}

bool NdjsonEventReader::next(MarketDataEvent& event) {
  while (std::getline(input_, line_)) {
    if (line_.empty()) continue;
    if (parseMarketDataEvent(line_, event)) return true;
    std::cerr << "warning: skipping unparseable line in " << path_ << '\n';
  }
  return false;
}

bool parseMarketDataEvent(const std::string& line, MarketDataEvent& event) {
  const char* s = line.c_str();
  const char* end = s + line.size();
  Scanner sc{s, end};
  sc.skipWs();
  if (sc.p >= sc.end || *sc.p != '{') return false;
  ++sc.p;
  sc.skipWs();

  bool ok_recv = false, ok_hd = false, ok_action = false, ok_side = false;
  bool ok_price = false, ok_size = false, ok_order = false, ok_flags = false;

  while (sc.p < sc.end && *sc.p != '}') {
    const char *ks, *ke;
    if (!sc.readStr(ks, ke)) return false;
    sc.skipWs();
    if (sc.p >= sc.end || *sc.p != ':') return false;
    ++sc.p;
    sc.skipWs();

    const std::size_t klen = static_cast<std::size_t>(ke - ks);

    if (klen == 7 && std::memcmp(ks, "ts_recv", 7) == 0) {
      if (!scanTimestamp(sc.p, sc.end, event.ts_recv)) return false;
      ok_recv = true;
    } else if (klen == 2 && std::memcmp(ks, "hd", 2) == 0) {
      if (!parseHd(sc, event)) return false;
      ok_hd = true;
    } else if (klen == 6 && std::memcmp(ks, "action", 6) == 0) {
      const char *vs, *ve;
      if (!sc.readStr(vs, ve) || ve == vs) return false;
      event.action = *vs;
      ok_action = true;
    } else if (klen == 4 && std::memcmp(ks, "side", 4) == 0) {
      const char *vs, *ve;
      if (!sc.readStr(vs, ve) || ve == vs) return false;
      event.side = *vs;
      ok_side = true;
    } else if (klen == 5 && std::memcmp(ks, "price", 5) == 0) {
      if (!scanPrice(sc.p, sc.end, event.price)) return false;
      ok_price = true;
    } else if (klen == 4 && std::memcmp(ks, "size", 4) == 0) {
      if (!scanUint(sc.p, sc.end, event.size)) return false;
      ok_size = true;
    } else if (klen == 8 && std::memcmp(ks, "order_id", 8) == 0) {
      if (!scanUint(sc.p, sc.end, event.order_id)) return false;
      ok_order = true;
    } else if (klen == 5 && std::memcmp(ks, "flags", 5) == 0) {
      uint64_t v;
      if (!scanUint(sc.p, sc.end, v)) return false;
      event.flags = static_cast<uint8_t>(v);
      ok_flags = true;
    } else {
      if (!sc.skipVal()) return false;
    }

    sc.skipWs();
    if (sc.p < sc.end && *sc.p == ',') { ++sc.p; sc.skipWs(); }
  }

  return ok_recv && ok_hd && ok_action && ok_side &&
         ok_price && ok_size && ok_order && ok_flags;
}

std::vector<std::filesystem::path> findNdjsonFiles(
    const std::filesystem::path& root) {
  std::vector<std::filesystem::path> files;
  for (const auto& entry :
       std::filesystem::recursive_directory_iterator(root)) {
    if (!entry.is_regular_file()) continue;
    const auto& path = entry.path();
    const auto name = path.filename().string();
    if (path.extension() == ".json" &&
        name.find(".mbo.") != std::string::npos) {
      files.push_back(path);
    }
  }
  std::sort(files.begin(), files.end());
  return files;
}
