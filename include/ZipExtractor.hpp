#pragma once

#include <filesystem>
#include <vector>

class TempDirectory {
 public:
  TempDirectory();
  ~TempDirectory();

  TempDirectory(const TempDirectory&) = delete;
  TempDirectory& operator=(const TempDirectory&) = delete;

  const std::filesystem::path& path() const { return path_; }

 private:
  std::filesystem::path path_;
};

std::filesystem::path extractZip(const std::filesystem::path& zip_file,
                                 const std::filesystem::path& output_root);

std::vector<std::filesystem::path> extractZipsFromFolder(
    const std::filesystem::path& folder,
    const std::filesystem::path& output_root);
