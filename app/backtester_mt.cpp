#include "Merger.hpp"
#include "NdjsonReader.hpp"
#include "ZipExtractor.hpp"

#include <exception>
#include <iomanip>
#include <iostream>
#include <memory>
#include <vector>

namespace {

void printBenchmark(const char* name, const BenchmarkResult& result) {
  const double throughput =
      result.wall_seconds > 0.0
          ? static_cast<double>(result.total_messages) / result.wall_seconds
          : 0.0;
  std::cout << name << " summary\n";
  std::cout << "total messages: " << result.total_messages << '\n';
  std::cout << "first timestamp: " << result.first_timestamp << '\n';
  std::cout << "last timestamp: " << result.last_timestamp << '\n';
  std::cout << "wall-clock seconds: " << std::fixed << std::setprecision(3)
            << result.wall_seconds << '\n';
  std::cout << "throughput msg/sec: " << std::fixed << std::setprecision(2)
            << throughput << '\n';
}

// Collect all .mbo.json files from `folder`.
// Strategy:
//   1. Look for NDJSON files directly in the folder tree.
//   2. If none found, look for .zip archives, extract them to a temp directory,
//      then search the extracted trees.
// The TempDirectory (if created) is returned via `temp_out` so it outlives
// the returned file list.
std::vector<std::filesystem::path> collectFiles(
    const std::filesystem::path& folder,
    std::unique_ptr<TempDirectory>& temp_out) {
  auto files = findNdjsonFiles(folder);
  if (!files.empty()) return files;

  // No NDJSON files found — try extracting ZIPs.
  temp_out = std::make_unique<TempDirectory>();
  const auto roots = extractZipsFromFolder(folder, temp_out->path());
  for (const auto& root : roots) {
    auto found = findNdjsonFiles(root);
    files.insert(files.end(), found.begin(), found.end());
  }
  return files;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: backtester_mt <folder_with_ndjson_or_zips>\n";
    return 1;
  }

  try {
    std::unique_ptr<TempDirectory> temp;
    const auto files = collectFiles(argv[1], temp);

    if (files.empty()) {
      std::cerr << "no .mbo.json files found in " << argv[1] << '\n';
      return 1;
    }

    std::cout << "found NDJSON files: " << files.size() << '\n';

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
