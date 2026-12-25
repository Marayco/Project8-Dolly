#pragma once
// One of the game's objects that has a model, and mostly a skeleton: read as it stands, or shown another way for one drawn frame.
#include <cstdint>
#include <vector>

#include "core/body.h"
#include "plugin/ppc.h"

namespace dolly {
namespace game {
inline constexpr std::uint32_t kObjectManager = 0x82750260, kFirstComponent = 0x82223668, kComponent = 0x8221DB50;
inline constexpr std::uint32_t kSkeletonName = 0x222756D5, kModelName = 0x286A8D26;
inline constexpr std::uint32_t kName = 0x28, kKind = 0x1C, kFlags = 0x134;  // on an object
inline constexpr std::uint32_t kPaused = 1, kHidden = 4;                    // among the flags
inline constexpr std::uint32_t kOwner = 0x0C, kNext = 0x14;                 // on a component: its object, and the next of its sort
}  // namespace game

struct Body {
  std::uint32_t object = 0, cls = 0, component = 0, skeleton = 0, model = 0, bones = 0;

  bool Find(PPCContext& ctx, std::uint32_t from, std::uint32_t& print);  // print: mixes in the names of the bones
  bool Alive() const;                                                    // still the same thing in memory
  bool Hidden() const;
  bool Read(std::vector<Matrix>& out) const;  // adds bones + 1 parts
  void Show(PPCContext& ctx, const Matrix* parts, bool hidden);  // until PutBack
  void PutBack(PPCContext& ctx);

 private:
  struct Kept {
    std::uint32_t at = 0;
    std::vector<std::uint8_t> bytes;
    bool Keep(std::uint32_t from, std::size_t size);
    void Restore();
  };
  Kept root_, pose_, display_;
  bool shown_ = false;
  std::uint32_t Flags() const;
  std::uint32_t PoseAddress() const;
  void Submit(PPCContext& ctx, bool hidden) const;
};
}  // namespace dolly
