#include "plugin/body.h"

#include <cstring>

#include "plugin/guest.h"

namespace dolly {
using namespace game;
namespace {
constexpr std::uint32_t kSubmitModel = 0x82307500;           // (model, matrix, hidden, skeleton)
constexpr std::uint32_t kModel = 0x210, kDisplay = 0x260;    // on the model component: the model, and the matrix it was last submitted with
constexpr std::uint32_t kPosition = 0x70, kRotation = 0x90;  // on the object
constexpr std::uint32_t kPose = 0x04, kBoneCount = 0x220, kBoneNames = 0x224;  // on the skeleton
}  // namespace

bool Body::Kept::Keep(std::uint32_t from, std::size_t size) {
  bytes.resize(size);
  at = from && guest::Read(from, bytes.data(), size) ? from : 0;
  return at != 0;
}
void Body::Kept::Restore() {
  if (at) guest::Write(at, bytes.data(), bytes.size());
  at = 0;
}

std::uint32_t Body::Flags() const {
  std::uint32_t flags = 0;
  return guest::ReadU32(object + kFlags, flags) ? flags : 0;
}
bool Body::Hidden() const { return (Flags() & kHidden) != 0; }
std::uint32_t Body::PoseAddress() const {
  std::uint32_t at = 0;
  return guest::ReadU32(skeleton + kPose, at) ? at : 0;
}

bool Body::Find(PPCContext& ctx, std::uint32_t from, std::uint32_t& print) {
  object = 0;
  std::uint32_t names = 0;
  if (!from || !guest::ReadU32(from, cls)) return false;
  model = guest::Call(ctx, kComponent, {from, kModelName}).r3;
  if (!model) return false;
  component = guest::Call(ctx, kComponent, {from, kSkeletonName}).r3;
  skeleton = bones = 0;
  if (component) {
    if (!guest::ReadU32(component + 0x18, skeleton) || !skeleton || !guest::ReadU32(skeleton + kBoneCount, bones) || !guest::ReadU32(skeleton + kBoneNames, names) || !bones || bones > 512)
      return false;
    for (std::uint32_t i = 0; i < bones; ++i) {
      std::uint32_t name = 0;
      if (!guest::ReadU32(names + i * 32, name)) return false;
      print = (print ^ name) * 16777619u;
    }
  }
  object = from;
  return true;
}

bool Body::Alive() const {
  std::uint32_t c = 0, s = 0, b = 0, owner = 0, owner2 = 0;
  if (!object || !guest::ReadU32(object, c) || c != cls || !guest::ReadU32(model + kOwner, owner2) || owner2 != object) return false;
  return !component || (guest::ReadU32(component + 0x18, s) && s == skeleton && guest::ReadU32(component + kOwner, owner) && owner == object && guest::ReadU32(skeleton + kBoneCount, b) && b == bones);
}

bool Body::Read(std::vector<Matrix>& out) const {
  static std::vector<float> raw;
  raw.resize((bones + 1) * 16);
  const std::uint32_t at = bones ? PoseAddress() : 0;
  if (!guest::ReadFloats(model + kDisplay, raw.data(), 16) || (bones && (!at || !guest::ReadFloats(at, raw.data() + 16, static_cast<int>(bones * 16))))) return false;
  for (std::uint32_t p = 0; p <= bones; ++p) {
    Matrix m;
    for (int r = 0; r < 4; ++r) std::memcpy(&m.m[r * 3], &raw[p * 16 + r * 4], 12);
    out.push_back(m);
  }
  return true;
}

// The title does this once per update for every model. Doing it again before the draw replaces what it queued.
void Body::Submit(PPCContext& ctx, bool hidden) const {
  std::uint32_t drawn = 0;
  if (guest::ReadU32(model + kModel, drawn) && drawn) guest::Call(ctx, kSubmitModel, {drawn, model + kDisplay, hidden ? 1u : 0u, skeleton});
}

void Body::Show(PPCContext& ctx, const Matrix* parts, bool hidden) {
  const std::uint32_t at = bones ? PoseAddress() : 0;
  // Position, its copy, and the rotation lie together: +0x70 to +0xD0.
  if (!root_.Keep(object + kPosition, 0x60) || (bones && !pose_.Keep(at, bones * 64)) || !display_.Keep(model + kDisplay, 64)) {
    root_.at = pose_.at = display_.at = 0;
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
  if (bones) guest::WriteFloats(at, raw.data() + 16, static_cast<int>(bones * 16));
  Submit(ctx, hidden);
  shown_ = true;
}

void Body::PutBack(PPCContext& ctx) {
  if (!shown_) return;
  shown_ = false;
  if (!Alive()) {  // that memory belongs to something else by now
    root_.at = pose_.at = display_.at = 0;
    return;
  }
  pose_.Restore();
  root_.Restore();
  display_.Restore();
  Submit(ctx, Hidden());
}
}  // namespace dolly
