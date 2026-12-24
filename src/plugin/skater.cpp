#include "plugin/skater.h"

#include <cstring>

#include "plugin/guest.h"

namespace dolly::skater {
namespace {
constexpr std::uint32_t kSkaterManager = 0x8276F3DC, kLocalSkater = 0x822DF688;
constexpr std::uint32_t kObjectManager = 0x82750260, kFirstComponent = 0x82223668, kComponent = 0x8221DB50;
constexpr std::uint32_t kLockName = 0x5CB5CB7E, kBoardClass = 0xCDEB9229;
constexpr std::uint32_t kSkeletonName = 0x222756D5, kModelName = 0x286A8D26;
constexpr std::uint32_t kSubmitModel = 0x82307500;           // (model, matrix, hidden, skeleton)
constexpr std::uint32_t kModel = 0x210, kDisplay = 0x260;    // on the model component: the model, and the matrix it was last submitted with
constexpr std::uint32_t kFlags = 0x134, kHidden = 4;         // on the object
constexpr std::uint32_t kPosition = 0x70, kRotation = 0x90;  // on the object
constexpr std::uint32_t kPose = 0x04, kBoneCount = 0x220, kBoneNames = 0x224;  // on the skeleton

struct Saved {
  std::uint32_t at = 0;
  std::vector<std::uint8_t> bytes;
  bool Keep(std::uint32_t from, std::size_t size) {
    bytes.resize(size);
    at = from && guest::Read(from, bytes.data(), size) ? from : 0;
    return at != 0;
  }
  void Restore() {
    if (at) guest::Write(at, bytes.data(), bytes.size());
    at = 0;
  }
};

// One object with a skeleton and a model.
struct Body {
  std::uint32_t object = 0, cls = 0, component = 0, skeleton = 0, model = 0, bones = 0;
  Saved root, pose, display;

  std::uint32_t PoseAddress() const {
    std::uint32_t at = 0;
    return guest::ReadU32(skeleton + kPose, at) ? at : 0;
  }
  bool Find(PPCContext& ctx, std::uint32_t from, std::uint32_t& print) {
    object = 0;
    std::uint32_t names = 0;
    if (!from || !guest::ReadU32(from, cls)) return false;
    component = guest::Call(ctx, kComponent, {from, kSkeletonName}).r3;
    model = guest::Call(ctx, kComponent, {from, kModelName}).r3;
    if (!component || !model || !guest::ReadU32(component + 0x18, skeleton) || !skeleton || !guest::ReadU32(skeleton + kBoneCount, bones) ||
        !guest::ReadU32(skeleton + kBoneNames, names) || !bones || bones > 512)
      return false;
    for (std::uint32_t i = 0; i < bones; ++i) {
      std::uint32_t name = 0;
      if (!guest::ReadU32(names + i * 32, name)) return false;
      print = (print ^ name) * 16777619u;
    }
    object = from;
    return true;
  }
  bool Alive() const {
    std::uint32_t c = 0, s = 0, b = 0, owner = 0, owner2 = 0;
    return object && guest::ReadU32(object, c) && c == cls && guest::ReadU32(component + 0x18, s) && s == skeleton && guest::ReadU32(component + 0x0C, owner) &&
           owner == object && guest::ReadU32(model + 0x0C, owner2) && owner2 == object && guest::ReadU32(skeleton + kBoneCount, b) && b == bones;
  }
  bool Read(std::vector<Matrix>& out) const {
    static std::vector<float> raw;
    raw.resize((bones + 1) * 16);
    const std::uint32_t at = PoseAddress();
    if (!at || !guest::ReadFloats(model + kDisplay, raw.data(), 16) || !guest::ReadFloats(at, raw.data() + 16, static_cast<int>(bones * 16))) return false;
    for (std::uint32_t p = 0; p <= bones; ++p) {
      Matrix m;
      for (int r = 0; r < 4; ++r) std::memcpy(&m.m[r * 3], &raw[p * 16 + r * 4], 12);
      out.push_back(m);
    }
    return true;
  }
  // The title does this once per update for every model. Doing it again before the draw replaces what it queued.
  void Submit(PPCContext& ctx) const {
    std::uint32_t drawn = 0, flags = 0;
    guest::ReadU32(object + kFlags, flags);
    if (guest::ReadU32(model + kModel, drawn) && drawn) guest::Call(ctx, kSubmitModel, {drawn, model + kDisplay, flags & kHidden ? 1u : 0u, skeleton});
  }
  void Show(PPCContext& ctx, const Matrix* parts) {
    const std::uint32_t at = PoseAddress();
    // Position, its copy, and the rotation lie together: +0x70 to +0xD0.
    if (!root.Keep(object + kPosition, 0x60) || !pose.Keep(at, bones * 64) || !display.Keep(model + kDisplay, 64)) {
      root.at = pose.at = display.at = 0;
      return;
    }
    static std::vector<float> raw;
    raw.assign((bones + 1) * 16, 0.f);
    for (std::uint32_t p = 0; p <= bones; ++p) {
      for (int r = 0; r < 4; ++r) std::memcpy(&raw[p * 16 + r * 4], &parts[p].m[r * 3], 12);
      raw[p * 16 + 15] = 1;
    }
    guest::WriteFloats(object + kPosition, &raw[12], 4);
    guest::WriteFloats(object + kRotation, raw.data(), 12);
    guest::WriteFloats(model + kDisplay, raw.data(), 16);
    guest::WriteFloats(at, raw.data() + 16, static_cast<int>(bones * 16));
    Submit(ctx);
  }
  void PutBack(PPCContext& ctx) {
    if (!pose.at) return;
    pose.Restore();
    root.Restore();
    display.Restore();
    Submit(ctx);
  }
};
Body g_bodies[2];  // skater, board
std::uint32_t g_print = 0;

// The board is an object of its own, locked to the skater. The title keeps a list of every model, but not of every lock.
std::uint32_t BoardOf(PPCContext& ctx, std::uint32_t objects, std::uint32_t skater) {
  std::uint32_t model = guest::Call(ctx, kFirstComponent, {objects, kModelName}).r3;
  for (int i = 0; i < 4096 && model; ++i) {
    std::uint32_t object = 0, cls = 0, target = 0;
    if (!guest::ReadU32(model + 0x0C, object)) return 0;
    if (guest::ReadU32(object + 0x1C, cls) && cls == kBoardClass) {
      const std::uint32_t lock = guest::Call(ctx, kComponent, {object, kLockName}).r3;
      if (lock && guest::ReadU32(lock + 0x20, target) && target == skater + 0x54) return object;
    }
    if (!guest::ReadU32(model + 0x14, model)) return 0;
  }
  return 0;
}
}  // namespace

bool Find(PPCContext& ctx, std::string& problem) {
  std::uint32_t skaters = 0, objects = 0;
  g_print = 2166136261u;
  problem = "There is no skater to work with yet. Start skating first.";
  if (!guest::ReadU32(kSkaterManager, skaters) || !skaters || !guest::ReadU32(kObjectManager, objects) || !objects ||
      !g_bodies[0].Find(ctx, guest::Call(ctx, kLocalSkater, {skaters}).r3, g_print))
    return false;
  if (!g_bodies[1].Find(ctx, BoardOf(ctx, objects, g_bodies[0].object), g_print)) {
    g_bodies[0].object = 0;
    problem = "The skater's board could not be found.";
    return false;
  }
  problem.clear();
  return true;
}

bool Alive() { return g_bodies[0].Alive() && g_bodies[1].Alive(); }
std::vector<std::uint32_t> Objects() { return Alive() ? std::vector{g_bodies[0].object, g_bodies[1].object} : std::vector<std::uint32_t>{}; }
std::uint32_t Skeleton() { return g_print; }

bool Read(Pose& out) {
  out.parts.clear();
  return g_bodies[0].Read(out.parts) && g_bodies[1].Read(out.parts);
}

void Show(PPCContext& ctx, const Pose& pose) {
  if (pose.parts.size() != g_bodies[0].bones + g_bodies[1].bones + 2) return;
  g_bodies[0].Show(ctx, pose.parts.data());
  g_bodies[1].Show(ctx, pose.parts.data() + g_bodies[0].bones + 1);
}

void PutBack(PPCContext& ctx) {
  for (Body& b : g_bodies) b.PutBack(ctx);
}
}  // namespace dolly::skater
