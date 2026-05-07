#include "Merger.hpp"
#include "NdjsonReader.hpp"
#include "ZipExtractor.hpp"

#include <exception>
#include <iomanip>
#include <iostream>
#include <vector>

namespace {

void printBenchmark(const char* name, const BenchmarkResult& result) {
  const double throughput =
      result.wall_seconds > 0.0 ? result.total_messages / result.wall_seconds : 0.0;
  std::cout << name << " summary\n";
  std::cout << "total messages: " << result.total_messages << '\n';
  std::cout << "first timestamp: " << result.first_timestamp << '\n';
  std::cout << "last timestamp: " << result.last_timestamp << '\n';
  std::cout << "wall-clock seconds: " << std::fixed << std::setprecision(3)
            << result.wall_seconds << '\n';
  std::cout << "throughput msg/sec: " << std::fixed << std::setprecision(2)
            << throughput << '\n';
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: backtester_mt <path/to/folder_with_zips>\n";
    return 1;
  }

  try {
    TempDirectory temp;
    const auto extracted_roots = extractZipsFromFolder(argv[1], temp.path());
    std::vector<std::filesystem::path> files;
    for (const auto& root : extracted_roots) {
      auto found = findNdjsonFiles(root);
      files.insert(files.end(), found.begin(), found.end());
    }

    if (files.empty()) {
      std::cerr << "no .mbo.json files found in ZIP archives\n";
      return 1;
    }

    std::cout << "extracted NDJSON files: " << files.size() << '\n';

    const auto flat = runFlatMerger(files);
    printBenchmark("flat merger", flat);

    const auto hierarchy = runHierarchyMerger(files);
    printBenchmark("hierarchy merger", hierarchy);
  } catch (const std::exception& e) {
    std::cerr << "error: " << e.what() << '\n';
    return 1;
  }

  return 0;
}
