#include "Merger.hpp"

#include "NdjsonReader.hpp"

#include <chrono>
#include <functional>
#include <iostream>
#include <memory>
#include <queue>

namespace {

struct Slot {
  MarketDataEvent event;
  std::size_t source = 0;
};

struct SlotGreater {
  bool operator()(const Slot& a, const Slot& b) const {
    if (a.event.ts_event == b.event.ts_event) {
      return a.source > b.source;
    }
    return a.event.ts_event > b.event.ts_event;
  }
};

using Clock = std::chrono::steady_clock;

void updateSummary(BenchmarkResult& result, const MarketDataEvent& event) {
  if (result.total_messages == 0) {
    result.first_timestamp = event.ts_event;
  }
  result.last_timestamp = event.ts_event;
  ++result.total_messages;
}

BenchmarkResult dispatch(EventQueue& queue, Clock::time_point started) {
  BenchmarkResult result;
  MarketDataEvent event{};
  while (queue.waitPop(event)) {
    processMarketDataEvent(event);
    updateSummary(result, event);
  }
  result.wall_seconds = std::chrono::duration<double>(Clock::now() - started).count();
  return result;
}

void flatMergeWorker(const std::vector<std::shared_ptr<EventQueue>>& inputs, EventQueue& output) {
  try {
    std::priority_queue<Slot, std::vector<Slot>, SlotGreater> heap;

    for (std::size_t i = 0; i < inputs.size(); ++i) {
      MarketDataEvent event{};
      if (inputs[i]->waitPop(event)) {
        heap.push(Slot{event, i});
      }
    }

    while (!heap.empty()) {
      Slot slot = heap.top();
      heap.pop();
      output.push(slot.event);

      MarketDataEvent next{};
      if (inputs[slot.source]->waitPop(next)) {
        heap.push(Slot{next, slot.source});
      }
    }
  } catch (const std::exception& e) {
    std::cerr << "flat merger error: " << e.what() << '\n';
  }
  output.close();
}

void fileProducer(const std::filesystem::path& file, EventQueue& output) {
  try {
    NdjsonEventReader reader(file);
    MarketDataEvent event{};
    while (reader.next(event)) {
      output.push(event);
    }
  } catch (const std::exception& e) {
    std::cerr << "producer error for " << file << ": " << e.what() << '\n';
  }
  output.close();
}

void twoWayMerge(EventQueue& left, EventQueue& right, EventQueue& output) {
  MarketDataEvent l{};
  MarketDataEvent r{};
  bool has_left = left.waitPop(l);
  bool has_right = right.waitPop(r);

  while (has_left || has_right) {
    if (!has_right || (has_left && l.ts_event <= r.ts_event)) {
      output.push(l);
      has_left = left.waitPop(l);
    } else {
      output.push(r);
      has_right = right.waitPop(r);
    }
  }
  output.close();
}

std::shared_ptr<EventQueue> buildHierarchy(
    const std::vector<std::shared_ptr<EventQueue>>& inputs,
    std::vector<std::thread>& threads) {
  if (inputs.size() == 1) {
    return inputs.front();
  }

  std::vector<std::shared_ptr<EventQueue>> next;
  for (std::size_t i = 0; i < inputs.size(); i += 2) {
    if (i + 1 == inputs.size()) {
      next.push_back(inputs[i]);
      continue;
    }
    auto out = std::make_shared<EventQueue>();
    EventQueue& left = *inputs[i];
    EventQueue& right = *inputs[i + 1];
    EventQueue& output = *out;
    threads.emplace_back([&left, &right, &output] { twoWayMerge(left, right, output); });
    next.push_back(out);
  }
  return buildHierarchy(next, threads);
}

}  // namespace

BenchmarkResult runFlatMerger(const std::vector<std::filesystem::path>& files) {
  EventQueue merged;
  std::vector<std::shared_ptr<EventQueue>> inputs;
  std::vector<std::thread> producers;
  inputs.reserve(files.size());
  producers.reserve(files.size());

  const auto started = Clock::now();

  for (const auto& file : files) {
    auto queue = std::make_shared<EventQueue>();
    EventQueue& out = *queue;
    producers.emplace_back([file, &out] { fileProducer(file, out); });
    inputs.push_back(queue);
  }

  std::thread merger([&] { flatMergeWorker(inputs, merged); });
  BenchmarkResult result = dispatch(merged, started);
  merger.join();
  for (auto& producer : producers) {
    if (producer.joinable()) {
      producer.join();
    }
  }
  return result;
}

BenchmarkResult runHierarchyMerger(const std::vector<std::filesystem::path>& files) {
  if (files.empty()) {
    return {};
  }

  std::vector<std::shared_ptr<EventQueue>> inputs;
  std::vector<std::thread> threads;
  inputs.reserve(files.size());
  threads.reserve(files.size() * 2);

  const auto started = Clock::now();
  for (const auto& file : files) {
    auto queue = std::make_shared<EventQueue>();
    EventQueue& out = *queue;
    threads.emplace_back([file, &out] { fileProducer(file, out); });
    inputs.push_back(queue);
  }

  auto final_queue = buildHierarchy(inputs, threads);
  BenchmarkResult result = dispatch(*final_queue, started);

  for (auto& thread : threads) {
    if (thread.joinable()) {
      thread.join();
    }
  }
  return result;
}
