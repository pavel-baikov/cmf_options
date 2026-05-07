#include "ZipExtractor.hpp"

#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {

std::string shellQuote(const std::filesystem::path& path) {
  std::string s = path.string();
  std::string out = "'";
  for (char c : s) {
    if (c == '\'') {
      out += "'\\''";
    } else {
      out += c;
    }
  }
  out += "'";
  return out;
}

std::filesystem::path uniquePath(const std::filesystem::path& base,
                                 const std::string& prefix) {
  const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
  for (int i = 0; i < 1000; ++i) {
    auto candidate = base / (prefix + "-" + std::to_string(now) + "-" + std::to_string(i));
    if (!std::filesystem::exists(candidate)) {
      return candidate;
    }
  }
  throw std::runtime_error("failed to allocate temp directory");
}

}  // namespace

TempDirectory::TempDirectory() {
  path_ = uniquePath(std::filesystem::temp_directory_path(), "options-backtester");
  std::filesystem::create_directories(path_);
}

TempDirectory::~TempDirectory() {
  std::error_code ec;
  std::filesystem::remove_all(path_, ec);
}

std::filesystem::path extractZip(const std::filesystem::path& zip_file,
                                 const std::filesystem::path& output_root) {
  if (!std::filesystem::is_regular_file(zip_file)) {
    throw std::runtime_error("not a ZIP file: " + zip_file.string());
  }

  const auto output_dir = uniquePath(output_root, zip_file.stem().string());
  std::filesystem::create_directories(output_dir);

  int rc = 1;
  if (std::system("command -v unzip >/dev/null 2>&1") == 0) {
    std::string unzip_cmd = "unzip -qq " + shellQuote(zip_file) + " -d " + shellQuote(output_dir);
    rc = std::system(unzip_cmd.c_str());
  }
  if (rc != 0) {
    std::string py_cmd = "python3 -m zipfile -e " + shellQuote(zip_file) + " " + shellQuote(output_dir);
    rc = std::system(py_cmd.c_str());
  }
  if (rc != 0) {
    throw std::runtime_error("failed to extract ZIP: " + zip_file.string());
  }

  return output_dir;
}

std::vector<std::filesystem::path> extractZipsFromFolder(
    const std::filesystem::path& folder,
    const std::filesystem::path& output_root) {
  if (!std::filesystem::is_directory(folder)) {
    throw std::runtime_error("not a folder: " + folder.string());
  }

  std::vector<std::filesystem::path> extracted;
  std::vector<std::filesystem::path> zips;
  for (const auto& entry : std::filesystem::directory_iterator(folder)) {
    if (entry.is_regular_file() && entry.path().extension() == ".zip") {
      zips.push_back(entry.path());
    }
  }
  std::sort(zips.begin(), zips.end());

  for (const auto& zip : zips) {
    extracted.push_back(extractZip(zip, output_root));
  }
  return extracted;
}
