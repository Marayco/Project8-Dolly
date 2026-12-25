#pragma once
// The named values the title's scripts work with: its own structures, read where they lie, and new ones to hand to it.
#include <cstdint>

#include "plugin/guest.h"
#include "plugin/ppc.h"

namespace dolly {
// Named values for a script or one of the title's commands. The title keeps them in blocks of its own.
class Values {
 public:
  explicit Values(PPCContext& ctx) : ctx_(ctx), at_(guest::Call(ctx, 0x82091068, {8, 1}).r3) {
    if (at_) guest::Call(ctx_, 0x82211B90, {at_});
  }
  ~Values() {
    if (at_) guest::Call(ctx_, 0x82213B18, {at_}), guest::Call(ctx_, 0x82091118, {at_});
  }
  Values(const Values&) = delete;
  Values& operator=(const Values&) = delete;
  Values& Name(std::uint32_t name, std::uint32_t value) {
    if (at_) guest::Call(ctx_, 0x82214A50, {at_, name, value});
    return *this;
  }
  Values& Flag(std::uint32_t flag) { return Name(0, flag); }
  Values& Number(std::uint32_t name, std::uint32_t value) {
    if (at_) guest::Call(ctx_, 0x82214920, {at_, name, value});
    return *this;
  }
  Values& Real(std::uint32_t name, float value) {
    if (at_) guest::Call(ctx_, 0x822149A8, {at_, name}, value);
    return *this;
  }
  // Everything in a structure of the title's, copied.
  Values& All(std::uint32_t structure) {
    if (at_ && structure) guest::Call(ctx_, 0x82215B88, {at_, structure});
    return *this;
  }
  std::uint32_t at() const { return at_; }

  // A structure the title knows by name, also by the name of another; 0 when there is none.
  static std::uint32_t Global(std::uint32_t name);
  // A structure inside another.
  static std::uint32_t Inside(std::uint32_t structure, std::uint32_t name);

 private:
  PPCContext& ctx_;
  std::uint32_t at_;
};
}  // namespace dolly
