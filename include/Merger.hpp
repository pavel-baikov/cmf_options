#pragma once

#include "MarketDataEvent.hpp"
#include "ThreadSafeQueue.hpp"

#include <atomic>
#include <filesystem>
#include <memory>
#include <thread>
#include <vector>

using EventQueue = ThreadSafeQueue<MarketDataEvent>;

struct BenchmarkResult {
  uint64_t total_messages = 0;
  uint64_t first_timestamp = UNDEF_TIMESTAMP;
  uint64_t last_timestamp = UNDEF_TIMESTAMP;
  double wall_seconds = 0.0;
};

BenchmarkResult runFlatMerger(const std::vector<std::filesystem::path>& files);
BenchmarkResult runHierarchyMerger(const std::vector<std::filesystem::path>& files);
