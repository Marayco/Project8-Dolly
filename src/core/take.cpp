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
  std::vector<Joint>().swap(joints_);
  mends_.clear(), half_turns_.clear();
  studied_ = 0;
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

void Take::Study() const {
  if (studied_ == frames() && studied_board_ == board) return;
  studied_ = frames(), studied_board_ = board;
  mends_.clear(), half_turns_.clear();
  const std::size_t begins = split();
  joints_ = FindJoints(begins, frames(), [&](std::size_t i) { return pose(i); });
  if (begins == parts_) return;
  const std::vector<Joint> more = FindJoints(parts_ - begins, frames(), [&](std::size_t i) { return pose(i) + begins; });
  joints_.insert(joints_.end(), more.begin(), more.end());

  for (std::size_t i = 1; i < frames(); ++i)
    if (HalfTurned(pose(i - 1) + begins, pose(i) + begins, parts_ - begins)) half_turns_.push_back(i);

  struct Step {
    Vec3 move;
    float turn;
  };
  const auto step = [&](std::size_t i, std::size_t part) {
    const float *a = pose(i)[part].m, *b = pose(i + 1)[part].m;
    // Seen from above, by where the front and the side of it went.
    const float with = a[0] * b[0] + a[2] * b[2] + a[6] * b[6] + a[8] * b[8], across = a[2] * b[0] - a[0] * b[2] + a[8] * b[6] - a[6] * b[8];
    return Step{{b[9] - a[9], b[10] - a[10], b[11] - a[11]}, std::atan2(across, with)};
  };
  // How far a step is from anything between the one before and the one after.
  const auto off = [](Vec3 before, Vec3 now, Vec3 after) {
    const auto one = [](float a, float v, float b) { return v - std::clamp(v, std::min(a, b), std::max(a, b)); };
    return Vec3{one(before.x, now.x, after.x), one(before.y, now.y, after.y), one(before.z, now.z, after.z)};
  };
  const auto flat = [](Vec3 v) { return Vec3{v.x, 0, v.z}; };
  for (std::size_t i = 1; i + 2 < frames(); ++i) {
    if (times_[i + 2] - times_[i - 1] > 0.1) continue;
    // The frames next to it may have taken longer.
    const auto even = [&](std::size_t k, std::size_t part) {
      const Step s = step(k, part);
      const auto share = static_cast<float>((times_[i + 1] - times_[i]) / (times_[k + 1] - times_[k]));
      return Step{s.move * share, s.turn * share};
    };
    const Step before = even(i - 1, 0), now = step(i, 0), after = even(i + 1, 0);
    const Step board_before = even(i - 1, begins), board_now = step(i, begins), board_after = even(i + 1, begins);
    const Vec3 his = off(before.move, now.move, after.move), its = off(board_before.move, board_now.move, board_after.move);
    const float slow = std::min(Length(flat(before.move)), Length(flat(after.move)));
    if (std::max(Length(before.move), Length(after.move)) > 1 || std::max(Length(board_before.move), Length(board_after.move)) > 1) continue;
    if (Length(his - its) < 0.02f) {
      const Vec3 back = flat(his);
      if (Length(back) < 0.04f || Length(back) > 0.4f || Dot(back, before.move + after.move) > 0 || Length(flat(now.move)) > 0.6f * slow) continue;
      const float turn = now.turn - (before.turn + after.turn) / 2, same = board_now.turn - (board_before.turn + board_after.turn) / 2;
      mends_.push_back({i, back, std::fabs(turn) < 0.6f && std::fabs(turn - same) < 0.02f ? turn : 0, false});
    } else if (Length(his) < 0.05f && Length(its) > 0.08f && Length(its) < 0.4f && !marks_[i] && !marks_[i + 1]) {
      mends_.push_back({i, its, 0, true});
    }
  }
}

Matrix Take::Base(std::size_t frame, std::size_t part) const {
  constexpr float kFrames = 12, kBoardFrames = 6;
  Matrix out = pose(frame)[part];
  // Its other end catches the light in another way, so it stays the way round it was.
  if (part && (std::upper_bound(half_turns_.begin(), half_turns_.end(), frame) - half_turns_.begin()) % 2) out = HalfTurn(out);
  const auto left = [](float part) { return part >= 1 ? 0.f : 1 - part * part * (3 - 2 * part); };
  for (const Mend& m : mends_) {
    const bool after = frame > m.frame;
    const auto away = static_cast<float>(after ? frame - m.frame - 1 : m.frame - frame);
    if (m.board && (!part || !after)) continue;  // it would go through his feet before
    const float much = m.board ? left(away / kBoardFrames) : (after ? 0.5f : -0.5f) * left(away / kFrames);
    if (much == 0) continue;
    out.m[9] -= m.back.x * much, out.m[10] -= m.back.y * much, out.m[11] -= m.back.z * much;
    const float c = std::cos(m.turn * -much), s = std::sin(m.turn * -much);
    for (int r = 0; r < 3; ++r) {
      const float x = out.m[r * 3], z = out.m[r * 3 + 2];
      out.m[r * 3] = x * c + z * s, out.m[r * 3 + 2] = z * c - x * s;
    }
  }
  return out;
}

bool Take::At(double time, Pose& out) const {
  if (times_.empty()) return false;
  Study();
  out.parts.resize(parts_);
  const std::size_t n = frames(), begins = split();
  const Moment now = Find(time, n, [&](std::size_t i) { return times_[i]; });
  const std::size_t nearest = std::min(now.frame + (now.t >= 0.5f), n - 1);
  out.board_hidden = marks_[nearest] != 0;
  const float* near = &data_[nearest * stride()];
  std::memcpy(&out.eye, near, 12), std::memcpy(&out.view, near + 3, 36), out.fov = near[12];
  if (n < 2) return std::memcpy(out.parts.data(), pose(0), parts_ * sizeof(Matrix)), true;
  Still his[4], its[4];
  Matrix eyes[4];
  Still eye[4];
  for (std::size_t k = 0; k < 4; ++k) {
    if (now.frame + k < 1 || now.frame + k > n) continue;
    const std::size_t i = now.frame + k - 1;
    his[k] = {pose(i), Base(i, 0), times_[i]};
    if (begins < parts_) its[k] = {pose(i) + begins, Base(i, begins), times_[i]};
    // The game's own camera is a body of one part.
    const float* from = &data_[i * stride()];
    std::memcpy(eyes[k].m, from + 3, 36), std::memcpy(eyes[k].m + 9, from, 12);
    eye[k] = {&eyes[k], eyes[k], times_[i]};
  }
  SmoothBody(his, begins, now.t, joints_.data(), out.parts.data());
  SmoothBody(its, parts_ - begins, now.t, joints_.data() + (begins < parts_ ? begins : 0), out.parts.data() + begins);
  Matrix seen;
  SmoothBody(eye, 1, now.t, nullptr, &seen);
  std::memcpy(&out.view, seen.m, 36), std::memcpy(&out.eye, seen.m + 9, 12);
  const std::size_t i = now.frame;
  const auto spot = [&](std::size_t f) { return Vec3{data_[f * stride()], data_[f * stride() + 1], data_[f * stride() + 2]}; };
  if (!Jumped(spot(i), spot(i + 1), static_cast<float>(times_[i + 1] - times_[i]))) out.fov = data_[i * stride() + 12] + (data_[(i + 1) * stride() + 12] - data_[i * stride() + 12]) * now.t;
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
  if (!in.read(reinterpret_cast<char*>(&next.seconds), sizeof(double)) || !(next.seconds >= 0 && next.seconds <= kLongest)) return false;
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
    if (!(next.times_[i] > next.times_[i - 1]) || next.times_[i] > kLongest) return false;
  for (float v : next.data_)
    if (!std::isfinite(v)) return false;
  *this = std::move(next);
  problem.clear();
  return true;
}
}  // namespace dolly
