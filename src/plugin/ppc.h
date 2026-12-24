#pragma once
// The part of the runtime's guest register file that Dolly reads. The build hash pins this layout.
#include <cstddef>
#include <cstdint>

struct alignas(64) PPCContext {
  std::uint64_t r3, r0, r1, r2;
  std::uint64_t r[28];  // r4 to r31
  std::uint64_t lr, ctr, xer, reserved;
  std::uint32_t msr, cr[8], fpscr, vscr, last_indirect_target;
  void* thread_state;
  void* detour_frame;
  double f[32];
  alignas(16) std::uint8_t v[128][16];
  std::uint64_t& Gpr(int n) { return n == 3 ? r3 : n == 0 ? r0 : n == 1 ? r1 : n == 2 ? r2 : r[n - 4]; }
};
static_assert(offsetof(PPCContext, r) == 32 && offsetof(PPCContext, lr) == 256 && offsetof(PPCContext, msr) == 288);
static_assert(offsetof(PPCContext, thread_state) == 336 && offsetof(PPCContext, f) == 352 && offsetof(PPCContext, v) == 608);
