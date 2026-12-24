#include <cstdio>
#include <cstring>

#include "core/inflate.h"
#include "core/path.h"
#include "core/take.h"

using namespace dolly;
static int g_failed = 0;
static void Check(bool ok, int line, const char* text) {
  if (!ok) std::printf("FAILED line %d: %s\n", line, text), ++g_failed;
}
#define CHECK(...) Check((__VA_ARGS__), __LINE__, #__VA_ARGS__)
static bool Near(float a, float b, float e = 1e-3f) { return std::fabs(a - b) <= e; }
static bool Near(Vec3 a, Vec3 b, float e = 1e-3f) { return Length(a - b) <= e; }

static Key K(double t, Vec3 p, Angles a = {}, float fov = 60, Ease e = Ease::Smooth) { return {t, p, a, fov, e}; }

static void TestInflate() {
  // Made with zlib: one run with the built-in codes, one with its own, one stored as it is.
  const std::vector<std::uint8_t> fixed{203, 206, 76, 206, 78, 203, 201, 44, 80, 200, 134, 50, 0};
  const std::vector<std::uint8_t> own{53, 144, 129, 17, 192, 32, 8, 3, 23, 98, 169, 4, 194, 254, 35, 52, 193, 171, 122, 173, 202, 135, 128, 0, 138, 132, 7, 27, 187, 64, 55, 177, 57, 67, 251, 111, 138, 24, 202, 128, 41, 19, 254, 77, 97, 27, 228, 224, 137, 3, 82, 22, 139, 134, 21, 78, 114, 132, 44, 43, 59, 178, 50, 53, 115, 25, 178, 124, 44, 19, 153, 43, 142, 37, 147, 123, 36, 229, 220, 53, 119, 137, 183, 205, 40, 24, 26, 244, 69, 93, 196, 218, 239, 28, 238, 3, 253, 92, 66, 207, 196, 164, 205, 181, 85, 1, 94, 46, 209, 110, 238, 68, 235, 246, 78, 43, 157, 233, 166, 106, 87, 52, 204, 123, 92, 227, 41, 118, 83, 68, 58, 214, 240, 3};
  std::vector<std::uint8_t> out;
  CHECK(Inflate(fixed, out) && std::string(out.begin(), out.end()) == "kickflip kickflip");
  CHECK(Inflate(own, out) && out.size() == 300);
  std::uint32_t sum = 0;
  for (const std::uint8_t b : out) sum = sum * 31 + b;
  CHECK(sum == 3256529836u);
  CHECK(Inflate({1, 3, 0, 252, 255, 'a', 'b', 'c'}, out) && std::string(out.begin(), out.end()) == "abc");
  // Broken files fail, whatever they hold.
  for (std::size_t n = 0; n < own.size(); ++n) CHECK(!Inflate({own.begin(), own.begin() + static_cast<std::ptrdiff_t>(n)}, out));
  for (std::size_t i = 0; i < own.size(); ++i) {
    std::vector<std::uint8_t> bad = own;
    bad[i] ^= 0x55;
    Inflate(bad, out, 100000);
    CHECK(out.size() <= 100000);
  }
  CHECK(!Inflate(own, out, 299));
}

int main() {
  TestInflate();
  // Angles and bases agree, stay orthonormal and right-handed.
  for (float y = -3; y <= 3; y += 0.5f)
    for (float p = -1.4f; p <= 1.4f; p += 0.35f)
      for (float r = -3; r <= 3; r += 0.75f) {
        const Basis b = ToBasis(Angles{y, p, r});
        const Angles a = ToAngles(b);
        CHECK(Near(a.yaw, y) && Near(a.pitch, p) && Near(a.roll, r));
        CHECK(Near(Cross(b.right, b.up), b.back));
        const Basis q = ToBasis(ToQuat(b));
        CHECK(Near(q.right, b.right) && Near(q.up, b.up) && Near(q.back, b.back));
      }
  CHECK(Near(ToBasis(Angles{0, 0.5f, 0}).back * -1.f, Vec3{0, std::sin(0.5f), -std::cos(0.5f)}));  // positive pitch looks up

  Sample s;
  Path p;
  CHECK(!p.Evaluate(0, {}, s));
  p.Set(K(2, {100, 0, 0}, {}, 40));
  p.Set(K(0, {0, 0, 0}, {}, 60));
  p.Set(K(5, {100, 50, 0}, {}, 40));
  CHECK(p.keys().size() == 3 && p.keys()[0].time == 0 && p.keys()[2].time == 5);
  for (const Key& k : p.keys()) CHECK(p.Evaluate(k.time, {}, s) && Near(s.position, k.position) && Near(s.fov, k.fov));
  p.Evaluate(-5, {}, s), CHECK(Near(s.position, Vec3{}));
  p.Evaluate(99, {}, s), CHECK(Near(s.position, Vec3{100, 50, 0}));
  // Smooth: no jump in position or speed across a key, and the zoom never leaves its keys' range.
  Sample before, at, after;
  p.Evaluate(1.999, {}, before), p.Evaluate(2.0, {}, at), p.Evaluate(2.001, {}, after);
  CHECK(Near((at.position - before.position) * 1000.f, (after.position - at.position) * 1000.f, 0.6f));
  for (double t = 0; t <= 5; t += 0.01) p.Evaluate(t, {}, s), CHECK(s.fov >= 39.999f && s.fov <= 60.001f);
  // The same time always gives the same answer.
  Sample again;
  p.Evaluate(3.3, {}, s), p.Evaluate(3.3, {}, again), CHECK(s.position.x == again.position.x && s.fov == again.fov);

  // Turning takes the short way over the half turn; roll keeps full turns.
  Path turn;
  turn.Set(K(0, {}, {3.0f, 0, 0}, 60, Ease::Linear));
  turn.Set(K(1, {}, {-3.0f, 0, 2 * kPi}, 60));
  turn.Evaluate(0.5, {}, s), CHECK(Near(std::fabs(ToAngles(s.basis).yaw), kPi, 0.01f));
  CHECK(Near(std::fabs(ToAngles(s.basis).roll), kPi, 0.01f));

  // Easing.
  Path e;
  e.Set(K(0, {0, 0, 0}, {}, 60, Ease::Hold)), e.Set(K(1, {10, 0, 0}, {}, 60, Ease::Linear)), e.Set(K(2, {20, 0, 0}));
  e.Evaluate(0.9, {}, s), CHECK(Near(s.position.x, 0));
  e.Evaluate(1.25, {}, s), CHECK(Near(s.position.x, 12.5f));

  // Follow and look-at.
  Path f;
  f.Change({Aim::LookAt, Frame::Follow, {}}, {});
  f.Set(K(0, {0, 0, 100}));
  f.Evaluate(0, {500, 7, 9}, s), CHECK(Near(s.position, Vec3{500, 7, 109}) && Near(s.basis.back * -1.f, Vec3{0, 0, -1}));

  // Undo, redo, moving.
  CHECK(p.Remove(1) && p.keys().size() == 2 && p.Undo() && p.keys().size() == 3 && p.Redo() && p.keys().size() == 2 && p.Undo());
  CHECK(!p.Move(0, 5.001) && p.Move(0, 9) && p.keys()[2].time == 9 && p.Undo() && p.keys()[0].time == 0);
  CHECK(!p.Remove(7));

  // Files: exact round trip, and a bad file changes nothing.
  Path loaded;
  std::string problem;
  CHECK(loaded.Load(e.Save(), problem) && loaded.Save() == e.Save() && loaded.keys()[0].ease == Ease::Hold);
  const std::string good = loaded.Save();
  CHECK(!loaded.Load("hello", problem) && !problem.empty() && loaded.Save() == good);
  CHECK(!loaded.Load("project8-dolly-path 1\nkey 0 0 0 0 0 0 0 60 smooth\nkey 0 0 0 0 0 0 0 60 smooth\n", problem) && loaded.Save() == good);
  CHECK(!loaded.Load("project8-dolly-path 1\nkey 0 nonsense\n", problem) && loaded.Save() == good);

  // Takes: exact at recorded frames, blended between, the same every time, and safe against bad files.
  Take take;
  Pose pose, back;
  CHECK(!take.At(0, back) && !take.Add(0, pose));
  pose.parts.resize(3);
  take.skeleton = 77;
  for (int i = 0; i < 100; ++i) {
    for (int k = 0; k < 12; ++k) pose.parts[0].m[k] = i * 1.5f + k, pose.parts[2].m[k] = i * -0.25f + k;
    pose.eye = {i * 2.f, 0, 0};
    pose.view = ToBasis(Angles{i * 0.05f, 0, 0});
    pose.fov = 60 + i * 0.1f;
    CHECK(take.Add(i / 60.0, pose));
  }
  CHECK(!take.Add(1.0, pose) && take.frames() == 100 && Near(static_cast<float>(take.length()), 1.65f));
  CHECK(take.At(take.time(40), back) && back.parts[0].m[3] == 63.f && back.parts[2].m[0] == -10.f && back.eye.x == 80.f);
  CHECK(take.At(40.5 / 60, back) && Near(back.parts[0].m[0], 60.75f) && Near(ToAngles(back.view).yaw, 2.025f));
  CHECK(take.At(-1, back) && back.parts[0].m[0] == 0.f && take.At(50, back) && back.parts[0].m[0] == 148.5f);
  pose.parts.resize(4), CHECK(!take.Add(9, pose));
  const auto file = std::filesystem::temp_directory_path() / "dolly_tests.take";
  Take other;
  CHECK(take.Save(file, problem) && other.Load(file, problem) && other.frames() == 100 && other.skeleton == 77);
  for (int run = 0; run < 10; ++run)
    for (double t = 0; t < 1.7; t += 0.0071) {
      Pose a, b;
      take.At(t, a), other.At(t, b);
      CHECK(!std::memcmp(a.parts.data(), b.parts.data(), 3 * sizeof(Matrix)) && a.fov == b.fov);
    }
  std::filesystem::resize_file(file, std::filesystem::file_size(file) - 4);
  CHECK(!other.Load(file, problem) && !problem.empty() && other.frames() == 100);
  CHECK(!other.Load(file.parent_path() / "no such file", problem) && other.frames() == 100);
  std::filesystem::remove(file);

  std::printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
  return g_failed != 0;
}
