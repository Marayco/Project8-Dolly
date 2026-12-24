#include "core/build_check.h"

#include <windows.h>
#include <bcrypt.h>

#include <fstream>
#include <vector>

namespace dolly {
std::string Sha256(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  if (!in) return {};
  BCRYPT_HASH_HANDLE hash = nullptr;
  if (BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE, &hash, nullptr, 0, nullptr, 0, 0) != 0) return {};
  std::vector<char> buffer(1 << 20);
  bool ok = true;
  while (ok && in) {
    in.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    if (in.gcount() > 0)
      ok = BCryptHashData(hash, reinterpret_cast<PUCHAR>(buffer.data()), static_cast<ULONG>(in.gcount()), 0) == 0;
  }
  unsigned char digest[32];
  ok = ok && in.eof() && BCryptFinishHash(hash, digest, sizeof digest, 0) == 0;
  BCryptDestroyHash(hash);
  if (!ok) return {};
  std::string text;
  for (unsigned char b : digest) {
    text += "0123456789abcdef"[b >> 4];
    text += "0123456789abcdef"[b & 15];
  }
  return text;
}

std::string BuildProblem(const std::filesystem::path& dir) {
  const struct { const char* name; const char* sha; } files[] = {{"thps_p8.exe", kGameSha256}, {"rexkernel.dll", kKernelSha256}};
  for (const auto& f : files) {
    const std::string found = Sha256(dir / f.name);
    if (found.empty()) return std::string("Dolly could not read ") + f.name + " in the game folder.";
    if (found != f.sha)
      return std::string("Dolly only supports the official Project8Native 1.0.1 release for Windows. ") + f.name +
             " in this folder is a different version, so nothing was loaded.";
  }
  return {};
}
}  // namespace dolly
