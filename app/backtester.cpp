#include "MarketDataEvent.hpp"
#include "NdjsonReader.hpp"
#include "ZipExtractor.hpp"

#include <deque>
#include <exception>
#include <filesystem>
#include <iostream>

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: backtester <path/to/file.json|file.zip>\n";
    return 1;
  }

  try {
    const std::filesystem::path arg(argv[1]);
    std::vector<std::filesystem::path> files;

    std::unique_ptr<TempDirectory> temp;
    if (arg.extension() == ".zip") {
      temp = std::make_unique<TempDirectory>();
      const auto extracted = extractZip(arg, temp->path());
      files = findNdjsonFiles(extracted);
      if (files.empty()) {
        std::cerr << "no .mbo.json files found in archive\n";
        return 1;
      }
    } else {
      files.push_back(arg);
    }

    std::deque<MarketDataEvent> first;
    std::deque<MarketDataEvent> last;
    uint64_t total = 0;
    uint64_t first_ts = UNDEF_TIMESTAMP;
    uint64_t last_ts = UNDEF_TIMESTAMP;

    for (const auto& file : files) {
      NdjsonEventReader reader(file);
      MarketDataEvent event{};
      while (reader.next(event)) {
        if (first.size() < 10) {
          first.push_back(event);
        }
        if (last.size() == 10) {
          last.pop_front();
        }
        last.push_back(event);
        if (total == 0) {
          first_ts = event.ts_recv;
        }
        last_ts = event.ts_recv;
        ++total;
      }
    }

    std::cout << "first 10 events\n";
    for (const auto& event : first) {
      processMarketDataEvent(event);
    }

    std::cout << "last 10 events\n";
    for (const auto& event : last) {
      processMarketDataEvent(event);
    }

    std::cout << "summary\n";
    std::cout << "total messages: " << total << '\n';
    std::cout << "first timestamp (ts_recv): " << first_ts << '\n';
    std::cout << "last timestamp (ts_recv): " << last_ts << '\n';
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
  }

  return 0;
}
