#include "NdjsonReader.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace {

void skipSpace(const char*& p) {
  while (*p != '\0' && std::isspace(static_cast<unsigned char>(*p))) {
    ++p;
  }
}

bool parseUnsignedAt(const char* p, uint64_t& value) {
  skipSpace(p);
  if (*p == '"') {
    ++p;
    const char* end = p;
    while (*end != '\0' && *end != '"') {
      ++end;
    }
    auto result = std::from_chars(p, end, value);
    return result.ec == std::errc{} && result.ptr == end;
  }
  const char* end = p;
  while (*end != '\0' && std::isdigit(static_cast<unsigned char>(*end))) {
    ++end;
  }
  auto result = std::from_chars(p, end, value);
  return result.ec == std::errc{} && result.ptr == end;
}

bool parseIntAt(const char* p, int64_t& value) {
  skipSpace(p);
  const char* end = p;
  if (*end == '-') {
    ++end;
  }
  while (*end != '\0' && std::isdigit(static_cast<unsigned char>(*end))) {
    ++end;
  }
  auto result = std::from_chars(p, end, value);
  return result.ec == std::errc{} && result.ptr == end;
}

bool parseFixedPrice(const char* p, int64_t& value) {
  skipSpace(p);
  if (std::equal(p, p + 4, "null")) {
    value = UNDEF_PRICE;
    return true;
  }
  if (*p != '"') {
    return parseIntAt(p, value);
  }
  ++p;

  bool negative = false;
  if (*p == '-') {
    negative = true;
    ++p;
  }

  uint64_t whole = 0;
  while (std::isdigit(static_cast<unsigned char>(*p))) {
    whole = whole * 10 + static_cast<uint64_t>(*p - '0');
    ++p;
  }

  uint64_t frac = 0;
  uint64_t scale = 100000000ULL;
  if (*p == '.') {
    ++p;
    while (std::isdigit(static_cast<unsigned char>(*p)) && scale > 0) {
      frac += static_cast<uint64_t>(*p - '0') * scale;
      scale /= 10;
      ++p;
    }
    while (std::isdigit(static_cast<unsigned char>(*p))) {
      ++p;
    }
  }

  if (*p != '"') {
    return false;
  }

  const uint64_t magnitude = whole * 1000000000ULL + frac;
  value = negative ? -static_cast<int64_t>(magnitude) : static_cast<int64_t>(magnitude);
  return true;
}

int parse2(const char* p) {
  return (p[0] - '0') * 10 + (p[1] - '0');
}

int parse4(const char* p) {
  return (p[0] - '0') * 1000 + (p[1] - '0') * 100 + (p[2] - '0') * 10 +
         (p[3] - '0');
}

int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + static_cast<int>(doe) - 719468;
}

bool parseTimestamp(const char* p, uint64_t& value) {
  skipSpace(p);
  if (std::equal(p, p + 4, "null")) {
    value = UNDEF_TIMESTAMP;
    return true;
  }
  if (*p != '"') {
    return parseUnsignedAt(p, value);
  }
  ++p;
  if (std::char_traits<char>::length(p) < 20) {
    return false;
  }

  const int year = parse4(p);
  const int month = parse2(p + 5);
  const int day = parse2(p + 8);
  const int hour = parse2(p + 11);
  const int minute = parse2(p + 14);
  const int second = parse2(p + 17);
  p += 19;

  uint64_t nanos = 0;
  uint64_t scale = 100000000ULL;
  if (*p == '.') {
    ++p;
    while (std::isdigit(static_cast<unsigned char>(*p)) && scale > 0) {
      nanos += static_cast<uint64_t>(*p - '0') * scale;
      scale /= 10;
      ++p;
    }
    while (std::isdigit(static_cast<unsigned char>(*p))) {
      ++p;
    }
  }
  if (*p != 'Z') {
    return false;
  }

  const int64_t days = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
  const uint64_t seconds = static_cast<uint64_t>(days) * 86400ULL +
                           static_cast<uint64_t>(hour) * 3600ULL +
                           static_cast<uint64_t>(minute) * 60ULL +
                           static_cast<uint64_t>(second);
  value = seconds * 1000000000ULL + nanos;
  return true;
}

bool parseJsonUnsigned(const nlohmann::json& value, uint64_t& out) {
  if (value.is_string()) {
    const auto& s = value.get_ref<const std::string&>();
    auto result = std::from_chars(s.data(), s.data() + s.size(), out);
    return result.ec == std::errc{} && result.ptr == s.data() + s.size();
  }
  if (value.is_number_unsigned()) {
    out = value.get<uint64_t>();
    return true;
  }
  if (value.is_number_integer()) {
    const auto v = value.get<int64_t>();
    if (v < 0) {
      return false;
    }
    out = static_cast<uint64_t>(v);
    return true;
  }
  return false;
}

bool parseJsonTimestamp(const nlohmann::json& value, uint64_t& out) {
  if (value.is_null()) {
    out = UNDEF_TIMESTAMP;
    return true;
  }
  if (value.is_string()) {
    std::string encoded = "\"";
    encoded += value.get_ref<const std::string&>();
    encoded += "\"";
    return parseTimestamp(encoded.c_str(), out);
  }
  return parseJsonUnsigned(value, out);
}

bool parseJsonPrice(const nlohmann::json& value, int64_t& out) {
  if (value.is_null()) {
    out = UNDEF_PRICE;
    return true;
  }
  if (value.is_string()) {
    std::string encoded = "\"";
    encoded += value.get_ref<const std::string&>();
    encoded += "\"";
    return parseFixedPrice(encoded.c_str(), out);
  }
  if (value.is_number_integer()) {
    out = value.get<int64_t>();
    return true;
  }
  if (value.is_number_float()) {
    const auto s = value.dump();
    return parseFixedPrice(s.c_str(), out);
  }
  return false;
}

}  // namespace

NdjsonEventReader::NdjsonEventReader(const std::filesystem::path& path)
    : path_(path), input_(path) {
  if (!input_) {
    throw std::runtime_error("failed to open NDJSON file: " + path.string());
  }
}

bool NdjsonEventReader::next(MarketDataEvent& event) {
  while (std::getline(input_, line_)) {
    if (line_.empty()) {
      continue;
    }
    if (parseMarketDataEvent(line_, event)) {
      return true;
    }
  }
  return false;
}

bool parseMarketDataEvent(const std::string& line, MarketDataEvent& event) {
  try {
    const auto j = nlohmann::json::parse(line);
    const auto& hd = j.at("hd");

    uint64_t publisher = 0;
    uint64_t instrument = 0;
    uint64_t size = 0;
    uint64_t order = 0;
    uint64_t flags_value = 0;

    const auto action = j.at("action").get<std::string>();
    const auto side = j.at("side").get<std::string>();
    if (action.empty() || side.empty() ||
        !parseJsonTimestamp(j.at("ts_recv"), event.ts_recv) ||
        !parseJsonTimestamp(hd.at("ts_event"), event.ts_event) ||
        !parseJsonPrice(j.at("price"), event.price) ||
        !parseJsonUnsigned(hd.at("publisher_id"), publisher) ||
        !parseJsonUnsigned(hd.at("instrument_id"), instrument) ||
        !parseJsonUnsigned(j.at("size"), size) ||
        !parseJsonUnsigned(j.at("order_id"), order) ||
        !parseJsonUnsigned(j.at("flags"), flags_value)) {
      return false;
    }

    event.publisher_id = static_cast<uint16_t>(publisher);
    event.instrument_id = static_cast<uint32_t>(instrument);
    event.size = size;
    event.order_id = order;
    event.flags = static_cast<uint8_t>(flags_value);
    event.action = action.front();
    event.side = side.front();
    return true;
  } catch (const nlohmann::json::exception&) {
    return false;
  }
}

std::vector<std::filesystem::path> findNdjsonFiles(const std::filesystem::path& root) {
  std::vector<std::filesystem::path> files;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(root)) {
    if (!entry.is_regular_file()) {
      continue;
    }
    const auto path = entry.path();
    const auto name = path.filename().string();
    if (path.extension() == ".json" && name.find(".mbo.") != std::string::npos) {
      files.push_back(path);
    }
  }
  std::sort(files.begin(), files.end());
  return files;
}
