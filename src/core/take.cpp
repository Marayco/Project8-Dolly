#include "core/take.h"

#include <algorithm>
#include <cstring>
#include <fstream>

#include "core/path.h"

namespace dolly {
namespace {
struct Header {
  char magic[8];
  std::uint32_t version, skeleton, parts, frames;
};
constexpr char kMagic[8] = {'P', '8', 'D', 'O', 'L', 'L', 'Y', 'T'};
constexpr std::uint32_t kMaxParts = 512, kMaxFrames = 60 * 60 * 30;
static_assert(sizeof(Basis) == 36 && sizeof(Vec3) == 12 && sizeof(Matrix) == 48);
}  // namespace

void Take::Clear() {
  times_.clear();
  data_.clear();
  parts_ = 0;
}

bool Take::Add(double time, const Pose& p) {
  if (times_.empty()) {
    if (p.parts.empty() || p.parts.size() > kMaxParts) return false;
    parts_ = p.parts.size();
    time = 0;
  } else if (time <= times_.back() || p.parts.size() != parts_ || times_.size() >= kMaxFrames) {
    return false;
  }
  times_.push_back(time);
  const std::size_t at = data_.size();
  data_.resize(at + stride());
  float* f = &data_[at];
  std::memcpy(f, &p.eye, 12);
  std::memcpy(f + 3, &p.view, 36);
  f[12] = p.fov;
  std::memcpy(f + 13, p.parts.data(), parts_ * 48);
  return true;
}

bool Take::At(double time, Pose& out) const {
  if (times_.empty()) return false;
  const auto after = std::upper_bound(times_.begin(), times_.end(), time);
  const std::size_t j = std::min<std::size_t>(after - times_.begin(), times_.size() - 1), i = j && after != times_.begin() ? (after == times_.end() ? j : j - 1) : 0;
  const float t = i == j ? 0.f : static_cast<float>((time - times_[i]) / (times_[j] - times_[i]));
  const float *a = &data_[i * stride()], *b = &data_[j * stride()];
  out.parts.resize(parts_);
  // Neighbouring frames are a sixtieth of a second apart, so blending the axes directly stays within a percent of a rigid turn.
  const auto blend = [&](float* to, std::size_t from, std::size_t n) {
    if (t <= 0) std::memcpy(to, a + from, n * sizeof(float));
    else
      for (std::size_t k = 0; k < n; ++k) to[k] = a[from + k] + (b[from + k] - a[from + k]) * t;
  };
  blend(&out.eye.x, 0, 3);
  blend(&out.fov, 12, 1);
  blend(out.parts[0].m, 13, parts_ * 12);
  Basis from, to;
  std::memcpy(&from, a + 3, 36);
  std::memcpy(&to, b + 3, 36);
  out.view = t <= 0 ? from : ToBasis(Slerp(ToQuat(from), ToQuat(to), t));
  return true;
}

bool Take::Save(const std::filesystem::path& file, std::string& problem) const {
  if (times_.empty()) {
    problem = "There is no take to save.";
    return false;
  }
  std::filesystem::path part = file;
  part += L".part";
  {
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    Header h{{}, 2, skeleton, static_cast<std::uint32_t>(parts_), static_cast<std::uint32_t>(times_.size())};
    std::memcpy(h.magic, kMagic, 8);
    out.write(reinterpret_cast<const char*>(&h), sizeof h);
    out.write(reinterpret_cast<const char*>(times_.data()), static_cast<std::streamsize>(times_.size() * sizeof(double)));
    out.write(reinterpret_cast<const char*>(data_.data()), static_cast<std::streamsize>(data_.size() * sizeof(float)));
    out.flush();
    if (!out) {
      problem = "The take could not be written.";
      out.close();
      std::error_code ignored;
      std::filesystem::remove(part, ignored);
      return false;
    }
  }
  std::error_code error;
  std::filesystem::rename(part, file, error);
  if (error) problem = "The take could not be put in place.";
  return !error;
}

bool Take::Load(const std::filesystem::path& file, std::string& problem) {
  std::ifstream in(file, std::ios::binary | std::ios::ate);
  problem = "The take could not be opened.";
  if (!in) return false;
  const auto size = static_cast<std::uint64_t>(in.tellg());
  in.seekg(0);
  Header h{};
  in.read(reinterpret_cast<char*>(&h), sizeof h);
  problem = "This is not a Dolly take, or it is from another version of Dolly.";
  if (!in || std::memcmp(h.magic, kMagic, 8) || h.version != 2 || !h.parts || h.parts > kMaxParts || !h.frames || h.frames > kMaxFrames) return false;
  Take next;
  next.skeleton = h.skeleton;
  next.parts_ = h.parts;
  problem = "The take is damaged: its size does not match.";
  if (size != sizeof h + h.frames * (sizeof(double) + next.stride() * sizeof(float))) return false;
  next.times_.resize(h.frames);
  next.data_.resize(h.frames * next.stride());
  in.read(reinterpret_cast<char*>(next.times_.data()), static_cast<std::streamsize>(h.frames * sizeof(double)));
  in.read(reinterpret_cast<char*>(next.data_.data()), static_cast<std::streamsize>(next.data_.size() * sizeof(float)));
  problem = "The take is damaged.";
  if (!in || next.times_[0] != 0) return false;
  for (std::size_t i = 1; i < next.times_.size(); ++i)
    if (!(next.times_[i] > next.times_[i - 1]) || !std::isfinite(next.times_[i])) return false;
  for (float v : next.data_)
    if (!std::isfinite(v)) return false;
  *this = std::move(next);
  problem.clear();
  return true;
}
}  // namespace dolly
