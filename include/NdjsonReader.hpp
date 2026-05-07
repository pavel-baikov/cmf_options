#pragma once

#include "MarketDataEvent.hpp"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

class NdjsonEventReader {
 public:
  explicit NdjsonEventReader(const std::filesystem::path& path);

  bool next(MarketDataEvent& event);
  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
  std::ifstream input_;
  std::string line_;
};

bool parseMarketDataEvent(const std::string& line, MarketDataEvent& event);
std::vector<std::filesystem::path> findNdjsonFiles(const std::filesystem::path& root);
