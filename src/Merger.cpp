#include "Merger.hpp"

#include "NdjsonReader.hpp"

#include <chrono>
#include <iostream>
#include <memory>
#include <queue>

namespace {

// Per-file queue capacity: ~64K * 56 bytes ≈ 3.5 MB per file.
constexpr std::size_t kFileQueueCap = 65536;
// Intermediate / merged queue capacity.
constexpr std::size_t kMergedQueueCap = 131072;

struct Slot {
  MarketDataEvent event;
  std::size_t source = 0;
};

struct SlotGreater {
  bool operator()(const Slot& a, const Slot& b) const noexcept {
    if (a.event.ts_recv == b.event.ts_recv) return a.source > b.source;
    return a.event.ts_recv > b.event.ts_recv;
  }
};

using Clock = std::chrono::steady_clock;

void updateSummary(BenchmarkResult& result,
                   const MarketDataEvent& event) noexcept {
  if (result.total_messages == 0) result.first_timestamp = event.ts_recv;
  result.last_timestamp = event.ts_recv;
  ++result.total_messages;
}

// Dispatcher: reads from `queue` until closed, calls processMarketDataEvent.
// Intended to run on its own thread.
BenchmarkResult dispatch(EventQueue& queue, Clock::time_point started) {
  BenchmarkResult result;
  MarketDataEvent event{};
  while (queue.waitPop(event)) {
    processMarketDataEvent(event);
    updateSummary(result, event);
  }
  result.wall_seconds =
      std::chrono::duration<double>(Clock::now() - started).count();
  return result;
}

// Per-file producer thread: reads and parses the file, pushes events.
void fileProducer(const std::filesystem::path& file, EventQueue& output) {
  try {
    NdjsonEventReader reader(file);
    MarketDataEvent event{};
    while (reader.next(event)) output.push(event);
  } catch (const std::exception& e) {
    std::cerr << "producer error for " << file << ": " << e.what() << '\n';
  }
  output.close();
}

// ── Flat merger ───────────────────────────────────────────────────────────────

// Single-level k-way merge using a min-heap over the per-file queues.
void flatMergeWorker(const std::vector<EventQueue*>& inputs,
                     EventQueue& output) {
  try {
    std::priority_queue<Slot, std::vector<Slot>, SlotGreater> heap;

    for (std::size_t i = 0; i < inputs.size(); ++i) {
      MarketDataEvent event{};
      if (inputs[i]->waitPop(event)) heap.push(Slot{event, i});
    }

    while (!heap.empty()) {
      Slot slot = heap.top();
      heap.pop();
      output.push(slot.event);

      MarketDataEvent next{};
      if (inputs[slot.source]->waitPop(next))
        heap.push(Slot{next, slot.source});
    }
  } catch (const std::exception& e) {
    std::cerr << "flat merger error: " << e.what() << '\n';
  }
  output.close();
}

// ── Hierarchy merger ──────────────────────────────────────────────────────────

// Two-way merge between left and right into output.
void twoWayMerge(EventQueue& left, EventQueue& right, EventQueue& output) {
  MarketDataEvent l{}, r{};
  bool has_left = left.waitPop(l);
  bool has_right = right.waitPop(r);

  while (has_left || has_right) {
    if (!has_right || (has_left && l.ts_recv <= r.ts_recv)) {
      output.push(l);
      has_left = left.waitPop(l);
    } else {
      output.push(r);
      has_right = right.waitPop(r);
    }
  }
  output.close();
}

// Recursively build a binary merge tree.
// All EventQueue objects are owned by `owned`; raw pointers are passed to
// threads so there is no shared_ptr reference-count concurrency.
// Returns a raw pointer to the final merged queue (also in `owned`).
EventQueue* buildHierarchy(
    const std::vector<EventQueue*>& inputs,
    std::vector<std::unique_ptr<EventQueue>>& owned,
    std::vector<std::thread>& threads) {

  if (inputs.size() == 1) return inputs.front();

  std::vector<EventQueue*> next;
  next.reserve((inputs.size() + 1) / 2);

  for (std::size_t i = 0; i < inputs.size(); i += 2) {
    if (i + 1 == inputs.size()) {
      next.push_back(inputs[i]);
      continue;
    }
    EventQueue* left = inputs[i];
    EventQueue* right = inputs[i + 1];
    owned.push_back(std::make_unique<EventQueue>(kMergedQueueCap));
    EventQueue& out = *owned.back();
    threads.emplace_back([left, right, &out] {
      twoWayMerge(*left, *right, out);
    });
    next.push_back(&out);
  }
  return buildHierarchy(next, owned, threads);
}

}  // namespace

// ── Public API ────────────────────────────────────────────────────────────────

BenchmarkResult runFlatMerger(const std::vector<std::filesystem::path>& files) {
  // Central ownership: all queues live here, threads get raw references.
  std::vector<std::unique_ptr<EventQueue>> owned;
  owned.reserve(files.size() + 1);

  const auto started = Clock::now();

  std::vector<EventQueue*> inputs;
  std::vector<std::thread> producers;
  inputs.reserve(files.size());
  producers.reserve(files.size());

  for (const auto& file : files) {
    owned.push_back(std::make_unique<EventQueue>(kFileQueueCap));
    EventQueue& out = *owned.back();
    producers.emplace_back([file, &out] { fileProducer(file, out); });
    inputs.push_back(&out);
  }

  owned.push_back(std::make_unique<EventQueue>(kMergedQueueCap));
  EventQueue& merged = *owned.back();

  std::thread merger([&] { flatMergeWorker(inputs, merged); });

  // Dispatcher runs on its own thread as required by the spec.
  BenchmarkResult result;
  std::thread dispatcher([&] { result = dispatch(merged, started); });

  dispatcher.join();
  merger.join();
  for (auto& p : producers) p.join();

  return result;
}

BenchmarkResult runHierarchyMerger(
    const std::vector<std::filesystem::path>& files) {
  if (files.empty()) return {};

  // Central ownership: all queues (leaf + intermediate) live here.
  std::vector<std::unique_ptr<EventQueue>> owned;
  owned.reserve(files.size() * 2);

  std::vector<std::thread> threads;
  threads.reserve(files.size() * 2);

  const auto started = Clock::now();

  std::vector<EventQueue*> leaf_ptrs;
  leaf_ptrs.reserve(files.size());

  for (const auto& file : files) {
    owned.push_back(std::make_unique<EventQueue>(kFileQueueCap));
    EventQueue& out = *owned.back();
    threads.emplace_back([file, &out] { fileProducer(file, out); });
    leaf_ptrs.push_back(&out);
  }

  EventQueue* final_queue = buildHierarchy(leaf_ptrs, owned, threads);

  // Dispatcher runs on its own thread as required by the spec.
  BenchmarkResult result;
  std::thread dispatcher([&] { result = dispatch(*final_queue, started); });

  dispatcher.join();
  for (auto& t : threads) t.join();

  return result;
}
