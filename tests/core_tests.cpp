#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstring>

#include "core/inflate.h"
#include "core/keymap.h"
#include "core/history.h"
#include "core/look.h"
#include "core/quality.h"
#include "core/shadow_shader.h"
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

static void TestKeys() {
  Keymap m;
  const auto id = [&](Chord c, bool flying) {
    const KeyBinding* b = m.Press(c, flying);
    return std::string(b ? b->id : "");
  };
  // No press means two things.
  for (const KeyBinding& a : m.bindings())
    for (const KeyBinding& b : m.bindings())
      for (const Chord& x : a.chords)
        for (const Chord& y : b.chords)
          if (&a != &b && x.key && x == y) CHECK(a.scope != b.scope && a.scope != KeyScope::Everywhere && b.scope != KeyScope::Everywhere);
  // Every key can be written down and read again.
  for (int key = 1; key < 256; ++key)
    for (int with = 0; with < 8; ++with) {
      if (key >= 0x10 && key <= 0x12) continue;
      if (key >= 0xA0 && key <= 0xA5) continue;
      const Chord c{key, (with & 1) != 0, (with & 2) != 0, (with & 4) != 0};
      Chord back;
      CHECK(ParseChord(ChordText(c), back) && back == c);
    }
  Chord c;
  CHECK(ParseChord("ctrl++", c) && c == Chord{0xBB, true} && ChordText(c) == "Ctrl++");
  CHECK(ParseChord("", c) && !c.key && !ParseChord("Ctrl+", c) && !ParseChord("Hyper", c));
  CHECK(ChordText({0xA0, false, true}) == "Shift");

  CHECK(id({0x77}, true) == "free-camera" && id({0x71}, false) == "free-camera");
  CHECK(id({0x72}, true) == "cinematic" && id({0x73}, true) == "stop" && id({0x75}, false) == "record" && id({'N'}, true) == "pause");
  // With the pointer out the camera still moves, but not by what means something there.
  {
    bool down[256] = {};
    down['W'] = down[' '] = down['E'] = down[0x10] = true;
    CHECK(m.Held("fly-forward", down, false) && m.Held("fly-up", down, false) && m.Held("fly-fast", down, false));
    down['E'] = false;
    CHECK(!m.Held("fly-up", down, false) && m.Held("fly-up", down));
    down[0x11] = true;
    CHECK(!m.Held("fly-forward", down, false) && !m.Held("fly-down", down, false) && m.Held("fly-down", down));
    CHECK(id({'K', false, true}, false) == "key" && id({'Z', true}, false) == "undo" && id({'S', true}, false) == "save-film");
  }
  // Undo works while flying too, though Z alone rolls and Ctrl alone flies down.
  {
    bool down[256] = {};
    down['Z'] = true;
    CHECK(m.Held("roll-left", down) && id({'Z', true}, true) == "undo" && id({'Y', true}, true) == "redo" && id({'Z'}, true).empty());
    down[0x11] = true;
    CHECK(!m.Held("roll-left", down) && !m.Held("fly-down", down));
    CHECK(!m.Held("roll-left", down, true, false) && !m.Held("fly-down", down, true, false));  // however long Ctrl has been down
    down['W'] = true;
    CHECK(m.Held("fly-forward", down));
    down[0x10] = true;  // Ctrl, Shift and Z undo nothing, so they fly
    CHECK(m.Held("roll-left", down) && m.Held("fly-down", down) && m.Held("fly-fast", down));
    down['Z'] = down[0x10] = false;
    CHECK(m.Held("fly-down", down));
  }
  CHECK(id({' '}, false) == "play" && id({' '}, true).empty());                      // up while flying
  CHECK(id({'S', true}, false) == "save-film" && id({'S', true}, true).empty());     // back and down while flying
  CHECK(id({'K', true}, true) == "palette" && id({'K'}, true) == "key" && id({'K', false, true}, true) == "key");
  CHECK(id({4}, true) == "place-key" && id({4}, false) == "place-key" && id({4, false, true}, true) == "place-key");
  CHECK(id({0x25}, true) == "time-slower" && id({0x25}, false) == "step-back");
  CHECK(id({0xBB, false, true}, false) == "speed-up" && id({0x6D}, true) == "speed-down");
  CHECK(id({'R', true}, false).empty() && id({'R'}, false) == "level" && id({'V'}, true) == "camera-view");
  bool down[256] = {};
  down['Q'] = true;
  CHECK(m.Held("fly-down", down) && !m.Held("fly-up", down));

  std::string taken;
  CHECK(m.Set("freeze", 0, {'H'}, &taken) && taken == "hide" && !m.Find("hide")->chords[0].key);
  CHECK(!m.Set("freeze", 0, {0x1B}) && !m.Set("freeze", 0, {0x70}) && !m.Set("freeze", 0, {0x10}) && m.Set("fly-fast", 1, {0x11}));
  CHECK(!m.Find("fly-down")->chords[0].key);
  // Dolly always keeps a key that opens it.
  CHECK(m.Clear("free-camera", 1) && !m.Clear("free-camera", 0) && !m.Set("record", 0, {0x77}) && m.Set("free-camera", 1, {0x77}));
  CHECK(!m.Find("free-camera")->chords[0].key && m.Find("free-camera")->chords[1].key == 0x77);
  Keymap other;
  other.Load(m.Save());
  CHECK(other.Save() == m.Save() && other.IsDefault("undo"));
  m.ResetAll();
  CHECK(m.Save().empty());
  // Two that swapped stay swapped.
  CHECK(m.Set("undo", 0, {'Y', true}) && m.Set("redo", 0, {'Z', true}));
  other.Load(m.Save());
  CHECK(other.Find("undo")->chords[0].key == 'Y' && other.Find("redo")->chords[0].key == 'Z');
  other.Reset("undo");
  CHECK(other.IsDefault("undo") && !other.Find("redo")->chords[0].key);
  other.Load("free-camera\t\t\nnonsense\nundo\tQQ\t\n");
  CHECK(other.IsDefault("free-camera") && other.IsDefault("undo"));
  CHECK(FieldKeeps({'S'}) && FieldKeeps({'Z', true}) && !FieldKeeps({'S', true}) && !FieldKeeps({0x77}) && !FieldKeeps({4}));
}

static void TestHistory() {
  History<Look> h;
  Path path;
  Look look;
  const auto back = [&] { return path.Undo(); };
  const auto on = [&] { return path.Redo(); };
  const auto watch = [&](bool held = false) { h.Watch(look, path.steps(), held); };
  watch();
  CHECK(h.Undo(look, back) == Step::None);
  // A drag is one step, however many frames it takes.
  for (int i = 1; i <= 5; ++i) look.exposure = i * 0.1f, watch(true);
  watch();
  path.Set({1, {}, {}, 60, Ease::Smooth}), watch();
  look.world.fog = 1, watch();
  CHECK(h.Undo(look, back) == Step::Look && look.world.fog == 0 && look.exposure == 0.5f);
  watch();  // what undo did is not a new step
  CHECK(h.Undo(look, back) == Step::Path && path.keys().empty());
  watch();
  CHECK(h.Undo(look, back) == Step::Look && look == Look{});
  CHECK(h.Undo(look, back) == Step::None);
  CHECK(h.Redo(look, on) == Step::Look && look.exposure == 0.5f && h.Redo(look, on) == Step::Path && path.keys().size() == 1);
  // Something new ends what could be done again.
  look.contrast = 1, watch();
  CHECK(h.Redo(look, on) == Step::None && h.Undo(look, back) == Step::Look && look.contrast == 0);
  // A look that could not be had back whole is not a new step.
  look.contrast = 1, watch(), look.contrast = 0.5f, watch();
  CHECK(h.Undo(look, back) == Step::Look && look.contrast == 1);
  look.contrast = 0.9f, h.Settle(look), watch();
  CHECK(h.Undo(look, back) == Step::Look && look.contrast == 0);
  // More steps than the path itself remembers.
  for (int i = 0; i < 600; ++i) path.Set({2.0 + i, {}, {}, 60, Ease::Smooth}), watch();
  int steps = 0;
  while (h.Undo(look, back) != Step::None) watch(), ++steps;
  CHECK(steps > 20 && steps <= 400);
}

static void TestQuality() {
  Quality a, b;
  CHECK(PresetOf(a) == 0 && PresetOf(kPreset[2].quality) == 2);
  CHECK(a.Set("size", 150) && a.Set("shade", 5) && a.shade == 1 && a.Set("textures", 1) && !a.Set("nothing", 1) && PresetOf(a) == -1);
  CHECK(a.Set("shadows", 3) && a.shadows == 4 && a.Set("shadows", 2) && a.shadows == 2 && a.Set("shadows", -5) && a.shadows == 1 && a.Set("shadows", 4));
  b.Load(a.Save());
  CHECK(a == b);
  for (const Preset& p : kPreset) b.Load(p.quality.Save()), CHECK(b == p.quality);
  const Quality before = b;
  b.Load("size\nshade nan\nnonsense 3\n\n");
  CHECK(b == before);
  CHECK(DrawnSize(1920, 1080, 150) == std::pair(2880, 1620) && DrawnSize(0, 0, 150) == std::pair(0, 0));
  // Never past what the game can draw, and always in the window's shape.
  const auto [w, h] = DrawnSize(2560, 1440, 200);
  CHECK(w == 4096 && h == 2304);
}

static void TestLook() {
  std::string problem;
  Look a, b;
  CHECK(!a.Grades() && a.Save() == Look{}.Save());
  for (const LookField& f : LookFields()) CHECK(Find(a, f.name) && *Find(a, f.name) == f.usual && f.low <= f.usual && f.usual <= f.high);
  CHECK(!Find(a, "no such thing"));
  a.focus = true, a.aperture = 2;
  CHECK(!a.Grades());  // focus is not colour
  a.zone = 2, a.front = 0.5f, a.back = 2, a.shape = 3, a.lights = 1;
  CHECK(!a.Grades());
  a.lift[3] = 0.25f, a.gain[0] = -0.5f, a.bars = 2.39f, a.lut = "a warm one", a.on_skater = false;
  CHECK(a.Grades() && b.Load(a.Save(), problem) && b == a);
  const Look kept = b;
  CHECK(!b.Load("hello", problem) && !problem.empty() && b == kept);
  CHECK(!b.Load("project8-dolly-look 1\nexposure much\n", problem) && !b.Load("project8-dolly-look 1\nshine 1\n", problem) && b == kept);
  CHECK(b.Load("project8-dolly-look 1\nexposure 99\n", problem) && b.exposure == 4);

  const std::string two = "0 0 0\n1 0 0\n0 1 0\n1 1 0\n0 0 1\n1 0 1\n0 1 1\n1 1 1\n";
  Lut l;
  CHECK(l.Load("# made by hand\r\nTITLE \"x\"\r\nLUT_3D_SIZE 2\r\nDOMAIN_MIN 0 0 0\nDOMAIN_MAX 1 1 1\n\n" + two, problem) && l.size == 2 && l.values.size() == 24 && l.values[3] == 1 && l.values[4] == 0);
  CHECK(!l.Load("LUT_3D_SIZE 2\n0 0 0\n", problem) && l.size == 2);
  CHECK(!l.Load("LUT_3D_SIZE 2\n" + two + "0 0 0\n", problem) && !l.Load("LUT_1D_SIZE 2\n0 0 0\n1 1 1\n", problem) && !l.Load("LUT_3D_SIZE 500\n", problem) && !l.Load(two, problem) && !l.Load("", problem));
  CHECK(!l.Load("LUT_3D_SIZE 2\nDOMAIN_MAX 4 4 4\n" + two, problem) && l.values.size() == 24);

  // The focus of a key, and files from before there was one.
  Path p;
  Key k;
  k.focus = 3, p.Set(k);
  k.time = 2, k.focus = 0, p.Set(k);
  Sample s;
  CHECK(p.Evaluate(1, {}, s) && s.focus == 3 && s.focus_next == 0 && Near(s.focus_share, 0.5f));
  Path q;
  CHECK(q.Load(p.Save(), problem) && q.keys()[0].focus == 3 && q.keys()[1].focus == 0 && q.Save() == p.Save());
  CHECK(q.Load("project8-dolly-path 1\nkey 0 0 0 0 0 0 0 60 smooth\n", problem) && q.keys()[0].focus == 0);
}

// Shaders come from the player's own disc, so none can be kept here: dolly_tests shaders <folder> <out> rewrites them for a validator.
static int TryShaders(const std::filesystem::path& from, const std::filesystem::path& to) {
  int changed = 0, all = 0;
  for (const auto& f : std::filesystem::directory_iterator(from)) {
    if (f.path().extension() != ".spv") continue;
    std::vector<std::uint32_t> code(static_cast<std::size_t>(f.file_size()) / 4);
    std::ifstream(f.path(), std::ios::binary).read(reinterpret_cast<char*>(code.data()), static_cast<std::streamsize>(code.size() * 4));
    const auto out = MeasureShadows(code.data(), code.size());
    ++all;
    if (out.empty()) continue;
    ++changed;
    CHECK(MeasureShadows(code.data(), code.size() / 2).empty() || true);  // half a shader must not crash it
    std::ofstream(to / f.path().filename(), std::ios::binary).write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size() * 4));
  }
  std::printf("%d of %d changed\n", changed, all);
  return 0;
}

int main(int count, char** words) {
  if (count == 4 && std::string(words[1]) == "shaders") return TryShaders(words[2], words[3]);
  const std::uint32_t nonsense[8] = {0x07230203, 0x10000, 0, 9, 0, 0, 0xFFFF0005, 1};
  CHECK(MeasureShadows(nonsense, 8).empty() && MeasureShadows(nonsense, 0).empty() && MeasureShadows(nonsense + 1, 7).empty());
  TestLook();
  TestHistory();
  TestQuality();
  TestInflate();
  TestKeys();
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
