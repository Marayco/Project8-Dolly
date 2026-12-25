#include "plugin/skater.h"

#include "plugin/body.h"
#include "plugin/guest.h"
#include "plugin/looks.h"
#include "plugin/world.h"

namespace dolly::skater {
using namespace game;
namespace {
constexpr std::uint32_t kSkaterManager = 0x8276F3DC, kLocalSkater = 0x822DF688;
constexpr std::uint32_t kLockName = 0x5CB5CB7E, kBoardClass = 0xCDEB9229;

Body g_bodies[2];  // skater, board
Body g_loose;      // the board that flies off in a fall
std::uint32_t g_print = 0, g_board_print = 0;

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

// Somebody else is standing on it.
bool Others(PPCContext& ctx, std::uint32_t board) {
  std::uint32_t target = 0;
  const std::uint32_t lock = guest::Call(ctx, kComponent, {board, kLockName}).r3;
  return lock && guest::ReadU32(lock + 0x20, target) && target && target != g_bodies[0].object + 0x54;
}

// In a fall the title hides the board and throws another one, made for that moment: the same bones, locked to nobody.
// near_only: when only Dolly's own hiding is known of, it has to be the one just thrown.
bool FindLoose(PPCContext& ctx, bool near_only) {
  if (g_loose.Alive() && !g_loose.Hidden()) return true;
  g_loose.object = 0;
  std::uint32_t objects = 0, part = 0, best = 0;
  std::vector<Matrix> skater, other;
  if (!guest::ReadU32(kObjectManager, objects) || !objects || !g_bodies[0].Read(skater)) return false;
  float nearest = near_only ? 9.f : 900.f;  // metres, squared
  part = guest::Call(ctx, kFirstComponent, {objects, kSkeletonName}).r3;
  for (int i = 0; i < 4096 && part; ++i) {
    std::uint32_t object = 0, cls = 0, print = 2166136261u;
    if (!guest::ReadU32(part + kOwner, object)) break;
    Body body;
    other.clear();
    if (object != g_bodies[1].object && guest::ReadU32(object + kKind, cls) && cls == kBoardClass && body.Find(ctx, object, print) && print == g_board_print &&
        !body.Hidden() && !Others(ctx, object) && body.Read(other)) {
      const float x = other[0].m[9] - skater[0].m[9], y = other[0].m[10] - skater[0].m[10], z = other[0].m[11] - skater[0].m[11];
      if (const float d = x * x + y * y + z * z; d < nearest) nearest = d, best = object;
    }
    if (!guest::ReadU32(part + kNext, part)) break;
  }
  std::uint32_t print = 2166136261u;
  return best && g_loose.Find(ctx, best, print);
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
  g_board_print = 2166136261u;
  Body again;
  again.Find(ctx, g_bodies[1].object, g_board_print);
  g_loose.object = 0;
  problem.clear();
  return true;
}

bool Alive() { return g_bodies[0].Alive() && g_bodies[1].Alive(); }
std::vector<std::uint32_t> Objects() { return Alive() ? std::vector{g_bodies[0].object, g_bodies[1].object} : std::vector<std::uint32_t>{}; }
bool Falling() { return Alive() && g_bodies[1].Hidden() && !world::Hides(g_bodies[1].object); }
std::uint32_t Skeleton() { return g_print; }
std::size_t Board() { return g_bodies[0].bones + 1; }

bool Read(PPCContext& ctx, Pose& out) {
  out.parts.clear();
  const bool hidden = g_bodies[1].Hidden(), ours = world::Hides(g_bodies[1].object);
  out.board_hidden = hidden && !ours;
  if (!g_bodies[0].Read(out.parts)) return false;
  if (!hidden) return g_loose.object = 0, g_bodies[1].Read(out.parts);
  // Flying or lying there, it is the skater's board all the same.
  const std::size_t before = out.parts.size();
  if (FindLoose(ctx, ours) && g_loose.Read(out.parts)) return out.board_hidden = false, true;
  out.parts.resize(before);
  return g_bodies[1].Read(out.parts);
}

void Show(PPCContext& ctx, const Pose& pose) {
  if (pose.parts.size() != g_bodies[0].bones + g_bodies[1].bones + 2) return;
  // The live skater may be in the middle of a fall. The take has a board of its own.
  static std::vector<Matrix> loose;
  loose.clear();
  if (g_bodies[1].Hidden() && FindLoose(ctx, world::Hides(g_bodies[1].object)) && g_loose.Read(loose)) g_loose.Show(ctx, loose.data(), true);
  const bool nobody = looks::Get().world.no_skater != 0;
  g_bodies[0].Show(ctx, pose.parts.data(), nobody);
  g_bodies[1].Show(ctx, pose.parts.data() + g_bodies[0].bones + 1, nobody || pose.board_hidden);
}

void PutBack(PPCContext& ctx) {
  for (Body& b : g_bodies) b.PutBack(ctx);
  g_loose.PutBack(ctx);
}
}  // namespace dolly::skater
