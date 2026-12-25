#include "core/take.h"

#include <algorithm>
#include <cmath>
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
constexpr std::size_t kPlace = 32, kWho = 4;  // bytes in the file
constexpr std::uint32_t kMaxParts = 512, kMaxFrames = 60 * 60 * 30;
static_assert(sizeof(Basis) == 36 && sizeof(Vec3) == 12 && sizeof(Matrix) == 48);
}  // namespace

void Take::Clear() {
  // A minute is almost 19 MB, and clear() alone would keep the room of the longest take there was.
  std::vector<double>().swap(times_);
  std::vector<float>().swap(data_);
  std::vector<std::uint8_t>().swap(marks_);
  parts_ = 0;
  cast.Clear();
  place.clear();
  skater = 0;
  peopled = false;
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
  marks_.push_back(p.board_hidden);
  const std::size_t at = data_.size();
  data_.resize(at + stride());
  float* f = &data_[at];
  std::memcpy(f, &p.eye, 12);
  std::memcpy(f + 3, &p.view, 36);
  f[12] = p.fov;
  std::memcpy(f + 13, p.parts.data(), parts_ * 48);
  return true;
}

void Take::GuessBoard() {
  if (peopled || !board || board >= parts_) return;
  const auto spot = [&](std::size_t frame, std::size_t part) {
    const float* m = &data_[frame * stride() + 13 + part * 12 + 9];
    return Vec3{m[0], m[1], m[2]};
  };
  for (std::size_t i = 1; i < frames(); ++i) {
    const Vec3 moved = spot(i, board) - spot(i - 1, board);
    marks_[i] = Dot(moved, moved) == 0 && Length(spot(i, board) - spot(i, 0)) > 0.03f;
  }
}

bool Take::At(double time, Pose& out) const {
  if (times_.empty()) return false;
  const auto after = std::upper_bound(times_.begin(), times_.end(), time);
  const std::size_t j = std::min<std::size_t>(after - times_.begin(), times_.size() - 1), i = j && after != times_.begin() ? (after == times_.end() ? j : j - 1) : 0;
  const float t = i == j ? 0.f : static_cast<float>((time - times_[i]) / (times_[j] - times_[i]));
  const float *a = &data_[i * stride()], *b = &data_[j * stride()];
  const float seconds = static_cast<float>(times_[j] - times_[i]);
  out.parts.resize(parts_);
  const auto *from = reinterpret_cast<const Matrix*>(a + 13), *to = reinterpret_cast<const Matrix*>(b + 13);
  const std::size_t split = board && board < parts_ ? board : parts_;
  BlendBody(from, to, split, t, seconds, out.parts.data());
  BlendBody(from + split, to + split, parts_ - split, t, seconds, out.parts.data() + split);
  out.board_hidden = marks_[t < 0.5f ? i : j] != 0;
  Vec3 eye, next;
  Basis view, turned;
  std::memcpy(&eye, a, 12), std::memcpy(&next, b, 12);
  std::memcpy(&view, a + 3, 36), std::memcpy(&turned, b + 3, 36);
  if (Jumped(eye, next, seconds)) {  // the game's camera cut to another place
    const bool later = t >= 0.5f;
    out.eye = later ? next : eye, out.view = later ? turned : view, out.fov = (later ? b : a)[12];
  } else {
    out.eye = eye + (next - eye) * t;
    out.fov = a[12] + (b[12] - a[12]) * t;
    out.view = t <= 0 ? view : ToBasis(Slerp(ToQuat(view), ToQuat(turned), t));
  }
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
    Header h{{}, peopled ? 5u : 2u, skeleton, static_cast<std::uint32_t>(parts_), static_cast<std::uint32_t>(times_.size())};
    std::memcpy(h.magic, kMagic, 8);
    out.write(reinterpret_cast<const char*>(&h), sizeof h);
    out.write(reinterpret_cast<const char*>(times_.data()), static_cast<std::streamsize>(times_.size() * sizeof(double)));
    out.write(reinterpret_cast<const char*>(data_.data()), static_cast<std::streamsize>(data_.size() * sizeof(float)));
    if (std::string others = place.substr(0, kPlace); peopled) others.resize(kPlace), others.append(reinterpret_cast<const char*>(&skater), kWho), others.append(marks_.begin(), marks_.end()), cast.Save(others), out.write(others.data(), static_cast<std::streamsize>(others.size()));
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

namespace {
// What is not a plain name is no name.
std::string PlaceFrom(const char* bytes) {
  const std::string place(bytes, strnlen(bytes, kPlace));
  return std::all_of(place.begin(), place.end(), [](char c) { return c >= 32 && c < 127; }) ? place : std::string{};
}
bool Ours(const Header& h) { return !std::memcmp(h.magic, kMagic, 8) && h.version >= 2 && h.version <= 5 && h.parts && h.parts <= kMaxParts && h.frames && h.frames <= kMaxFrames; }
}  // namespace

bool Take::Peek(const std::filesystem::path& file, Label& out) {
  std::ifstream in(file, std::ios::binary);
  Header h{};
  if (!in.read(reinterpret_cast<char*>(&h), sizeof h) || !Ours(h)) return false;
  Take shape;
  shape.parts_ = h.parts;
  Label next;
  in.seekg(static_cast<std::streamoff>(sizeof h + (h.frames - 1) * sizeof(double)));
  if (!in.read(reinterpret_cast<char*>(&next.seconds), sizeof(double)) || !std::isfinite(next.seconds)) return false;
  if (h.version >= 4) {
    char place[kPlace];
    in.seekg(static_cast<std::streamoff>(h.frames * shape.stride() * sizeof(float)), std::ios::cur);
    if (!in.read(place, kPlace)) return false;
    next.place = PlaceFrom(place);
    if (h.version >= 5 && !in.read(reinterpret_cast<char*>(&next.skater), kWho)) return false;
  }
  out = std::move(next);
  return true;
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
  if (!in || !Ours(h)) return false;
  Take next;
  next.skeleton = h.skeleton;
  next.parts_ = h.parts;
  problem = "The take is damaged: its size does not match.";
  const std::size_t before = h.version >= 5 ? kPlace + kWho : h.version == 4 ? kPlace : 0;  // 3 did not know the place yet, nor 4 the skater
  const std::uint64_t own = sizeof h + h.frames * (sizeof(double) + next.stride() * sizeof(float));
  if (h.version == 2 ? size != own : size < own) return false;
  next.times_.resize(h.frames);
  next.data_.resize(h.frames * next.stride());
  next.marks_.assign(h.frames, 0);
  in.read(reinterpret_cast<char*>(next.times_.data()), static_cast<std::streamsize>(h.frames * sizeof(double)));
  in.read(reinterpret_cast<char*>(next.data_.data()), static_cast<std::streamsize>(next.data_.size() * sizeof(float)));
  problem = "The take is damaged.";
  if (h.version > 2) {
    std::string others(static_cast<std::size_t>(size - own), 0);
    in.read(others.data(), static_cast<std::streamsize>(others.size()));
    if (!in || others.size() < before + h.frames || !next.cast.Load(others.data() + before + h.frames, others.size() - before - h.frames)) return false;
    std::copy_n(others.begin() + before, h.frames, next.marks_.begin());
    if (before) next.place = PlaceFrom(others.data());
    if (h.version >= 5) std::memcpy(&next.skater, others.data() + kPlace, kWho);
    next.peopled = true;
  }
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
