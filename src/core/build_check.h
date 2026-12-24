#pragma once
// The only game build Dolly loads on: the official Project8Native 1.0.1 release for Windows.
#include <filesystem>
#include <string>

namespace dolly {
inline constexpr char kGameSha256[] = "777a1fc5eb339ce4990c0632c71c5d8129de5cf3bb3b2cc37e7c6338dd9b31cc";
inline constexpr char kKernelSha256[] = "f0f4764dabb0788cdf21ed9a4152966299ba06acac161148bdb38a749eaf8de2";
std::string Sha256(const std::filesystem::path& file);  // empty when unreadable
// Empty when the folder holds the supported build, otherwise a sentence for the user.
std::string BuildProblem(const std::filesystem::path& game_dir);
}  // namespace dolly
