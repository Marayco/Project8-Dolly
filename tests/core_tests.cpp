#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <cstring>

#include "core/inflate.h"
#include "core/keymap.h"
#include "core/history.h"
#include "core/look.h"
#include "core/quality.h"
#include "core/stock.h"
#include "core/shadow_shader.h"
#include "core/span.h"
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

static void TestSpan() {
  const auto near_to = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
  Span s{0, 80};
  CHECK(s.Whole(80) && s.Holds(0) && s.Holds(80) && !s.Holds(81));
  // The moment under the pointer stays there.
  s.Zoom(0.5, 60, 0.75, 80);
  CHECK(near_to(s.size(), 40) && near_to(s.At(0.75), 60) && near_to(s.Part(60), 0.75) && !s.Whole(80));
  s.Zoom(0.5, 60, 0.75, 80);
  CHECK(near_to(s.from, 45) && near_to(s.to, 65));
  // Never past the ends of the take, never closer than the least, and never wider than the take.
  s.Move(-100, 80);
  CHECK(near_to(s.from, 0) && near_to(s.to, 20));
  s.Move(1000, 80);
  CHECK(near_to(s.from, 60) && near_to(s.to, 80));
  s.Zoom(1e-9, 80, 1, 80);
  CHECK(near_to(s.size(), Span::kLeast) && near_to(s.to, 80));
  s.Zoom(1e9, 79.9, 0.5, 80);
  CHECK(near_to(s.from, 0) && near_to(s.to, 80) && s.Whole(80));
  // Zooming out next to an end still shows the time, just not at the same part.
  s = {0, 10};
  s.Zoom(2, 9, 0.9, 80);
  CHECK(near_to(s.from, 0) && near_to(s.to, 20) && s.Holds(9));
  // The page turns, and not before it has to.
  s = {20, 30};
  s.Show(25, 80), s.Show(30, 80);
  CHECK(near_to(s.from, 20));
  s.Show(30.1, 80);
  CHECK(near_to(s.from, 29.1) && near_to(s.size(), 10));
  s.Show(29, 80);
  CHECK(near_to(s.from, 20) && s.Holds(29));
  s.Show(80, 80);
  CHECK(near_to(s.to, 80) && near_to(s.size(), 10));
  s.Show(0, 80);
  CHECK(near_to(s.from, 0) && near_to(s.size(), 10));
  // A take shorter than the least is whole, whatever is done.
  s = {0, 0.1};
  s.Zoom(0.5, 0.05, 0.5, 0.1);
  s.Move(1, 0.1);
  CHECK(near_to(s.from, 0) && near_to(s.to, 0.1) && s.Whole(0.1));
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
  // While flying, Ctrl is there to fly down with, at once and with any other key: nothing is undone or saved.
  {
    bool down[256] = {};
    down['Z'] = true;
    CHECK(m.Held("roll-left", down) && id({'Z', true}, true).empty() && id({'Y', true}, true).empty() && id({'O', true}, true).empty() && id({'Z'}, true).empty());
    down[0x11] = true;
    CHECK(m.Held("roll-left", down) && m.Held("fly-down", down));
    down['W'] = true;
    CHECK(m.Held("fly-forward", down));
    down[0x10] = true;
    CHECK(m.Held("roll-left", down) && m.Held("fly-down", down) && m.Held("fly-fast", down));
    down['Z'] = down[0x10] = false;
    CHECK(m.Held("fly-down", down));
    // With Ctrl free, it makes chords here too, and the other key does not fly at the same time.
    Keymap free;
    CHECK(free.Clear("fly-down", 0));
    down['Z'] = true;
    const KeyBinding* b = free.Press({'Z', true}, true);
    CHECK(b && std::string_view(b->id) == "undo" && !free.Held("roll-left", down) && free.Held("fly-forward", down));
    down[0x11] = false;
    CHECK(free.Held("roll-left", down));
  }
  CHECK(id({' '}, false) == "play" && id({' '}, true).empty());                      // up while flying
  CHECK(id({'S', true}, false) == "save-film" && id({'S', true}, true).empty());     // back and down while flying
  CHECK(id({'K', true}, true) == "key" && id({'K', true}, false) == "palette" && id({4, true}, true) == "place-key" && id({'P', true}, true) == "frame" && id({'K'}, true) == "key" && id({'K', false, true}, true) == "key");
  CHECK(id({4}, true) == "place-key" && id({4}, false) == "place-key" && id({4, false, true}, true) == "place-key");
  CHECK(id({0x25}, true) == "time-slower" && id({0x25}, false) == "step-back");
  CHECK(id({0xBB, false, true}, false) == "speed-up" && id({0x6D}, true) == "speed-down");
  CHECK(id({0xBB, true}, false) == "zoom-in" && id({0xBB, true, true}, false) == "zoom-in" && id({0x6D, true}, false) == "zoom-out" && id({'0', true}, false) == "zoom-all" && id({0xBB, true}, true) == "speed-up");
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
  CHECK(a.Set("textures", 7) && a.textures == 2 && a.Set("bounce", 0.4f) && a.Set("clean", 2) && a.clean == 1 && a.Set("smooth", 1));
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
  CHECK(b.Load("project8-dolly-look 1\r\nexposure 0.5\r\nlut warm.cube\r\n", problem) && b.exposure == 0.5f && b.lut == "warm.cube");
  b = kept;
  CHECK(!b.Load("project8-dolly-look 1\nexposure much\n", problem) && !b.Load("project8-dolly-look 1\nshine 1\n", problem) && b == kept);
  CHECK(b.Load("project8-dolly-look 1\nexposure 99\n", problem) && b.exposure == 4);

  // Everything new is off, so an old look opens as it was.
  CHECK(b.Load("project8-dolly-look 1\nbloom 0.4\nvignette 0.5\n", problem));
  Look old;
  old.bloom = 0.4f, old.vignette = 0.5f;
  CHECK(b == old);
  for (const char* name : StockNames()) {
    Lut stock;
    CHECK(Stock(name, stock) && stock.size == 33 && stock.values.size() == 33u * 33 * 33 * 3);
    // Greys get brighter from step to step, whatever happens to colours, and dark stays dark.
    float last = -1;
    for (int i = 0; i < 33; ++i) {
      const float* c = &stock.values[static_cast<std::size_t>(i) * (1 + 33 + 33 * 33) * 3];
      const float bright = 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
      CHECK(bright > last && (i || bright < 0.13f));
      last = bright;
    }
  }
  Lut none;
  CHECK(!Stock("None", none) && !Stock("", none));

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
  CHECK(q.Load("project8-dolly-path 1\r\naim free\r\nkey 0 0 0 0 0 0 0 60 smooth 0\r\n", problem) && q.keys().size() == 1);
  for (const char* key : {"-500 0 0 0 0 0 0 60 smooth", "1e12 0 0 0 0 0 0 60 smooth", "1 1e30 0 0 0 0 0 60 smooth"})
    CHECK(!q.Load(std::string("project8-dolly-path 1\nkey ") + key + "\n", problem) && q.keys().size() == 1);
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

// Takes are of the player's own skating and stay out of here too: dolly_tests take <file> <board> looks at every moment between two
// of its frames for a body that is not whole.
int TryTake(const char* file, int board) {
  Take take;
  std::string problem;
  if (!take.Load(file, problem)) return std::printf("%s\n", problem.c_str()), 1;
  take.board = board;
  const auto size = [&](const Pose& p) {
    float all = 0;
    for (int i = 1; i < board; ++i) all += Length({p.parts[i].m[9] - p.parts[1].m[9], p.parts[i].m[10] - p.parts[1].m[10], p.parts[i].m[11] - p.parts[1].m[11]});
    return all / board;
  };
  Pose a, b, half;
  int broken = 0, twisted = 0;
  float worst = 1;
  for (std::size_t i = 1; i < take.frames(); ++i) {
    take.At(take.time(i - 1), a), take.At(take.time(i), b), take.At((take.time(i - 1) + take.time(i)) / 2, half);
    const float share = size(half) / std::min(size(a), size(b));
    worst = std::min(worst, share);
    // No part may face where it faces in neither frame, but for a hand that the game turns over in one. Wheels do as they like.
    const auto facing = [](const Pose& p, std::size_t part, std::size_t base) {
      const float *m = p.parts[part].m, *by = p.parts[base].m;
      std::array<float, 9> out{};
      for (int k = 0; k < 9; ++k)
        for (int j = 0; j < 3; ++j) out[k] += m[k / 3 * 3 + j] * by[j * 3 + k % 3];
      return out;
    };
    for (std::size_t k = 1; k < static_cast<std::size_t>(board); ++k) {
      const auto x = facing(a, k, 0), y = facing(b, k, 0), z = facing(half, k, 0);
      float to_a = -1, to_b = -1;
      for (int n = 0; n < 9; ++n) to_a += x[n] * z[n], to_b += y[n] * z[n];
      if (std::max(to_a, to_b) / 2 < 0.6f) ++twisted;
    }
    if (share < 0.9f) ++broken, std::printf("%.2f s: %.0f%% of its size\n", take.time(i), share * 100);
  }
  std::printf("%zu frames, %d moments broken, smallest %.0f%%, %d parts twisted\n", take.frames(), broken, worst * 100, twisted);
  return broken != 0;
}

// In slow motion nothing may show where one recorded frame ends and the next begins, whatever the game did between them.
static void TestSmooth() {
  constexpr int kFrames = 120, kStall = 30, kStance = 45, kHalfTurn = 60, kTwist = 80;
  const auto place = [](float yaw, float pitch, Vec3 at) {
    const Basis b = ToBasis(Angles{yaw, pitch, 0});
    return Matrix{{b.right.x, b.right.y, b.right.z, b.up.x, b.up.y, b.up.z, b.back.x, b.back.y, b.back.z, at.x, at.y, at.z}};
  };
  const auto put = [](Vec3 v, const Matrix& m) {
    return Vec3{v.x * m.m[0] + v.y * m.m[3] + v.z * m.m[6] + m.m[9], v.x * m.m[1] + v.y * m.m[4] + v.z * m.m[7] + m.m[10], v.x * m.m[2] + v.y * m.m[5] + v.z * m.m[8] + m.m[11]};
  };
  // Turned about a spot of its own that stays with the body.
  const auto about = [&](float yaw, float pitch, Vec3 spot, float half) {
    Matrix m = place(yaw + half, pitch, {});
    const Vec3 to = put(spot, place(half, 0, {})), now = put(spot, m);
    m.m[9] = to.x - now.x, m.m[10] = to.y - now.y, m.m[11] = to.z - now.z;
    return m;
  };
  const Vec3 wrist{0.7f, 1.4f, 0.1f}, axle{0, 0.03f, 0.24f};
  Take take;
  float x = 0;
  for (int i = 0; i < kFrames; ++i) {
    if (i) x += i == kStall + 1 ? 0 : 0.22f;  // the game stops him for one frame as he jumps
    const float half = i > kStance ? kPi : 0;
    Pose p;
    p.parts = {place(0.2f - half, 0, {x, 0.2f, 3}), about(0, 0.3f * std::sin(i * 0.1f), {0, 1, 0}, half), about(i > kTwist ? 3 : 0.2f * std::sin(i * 0.2f), 0.2f * std::sin(i * 0.13f), wrist, half),
               about(0, 0, {}, half), place(i > kHalfTurn ? 0.2f + kPi : 0.2f, 0, {x, 0.1f, 3}), about(0, 0.4f * std::sin(i * 0.17f), axle, 0), place(0, 0, {})};
    p.eye = {x, 2, 0};
    CHECK(take.Add((i + (i % 3 == 1 ? 0.03 : 0)) / 60.0, p));  // no two frames take quite the same time
  }
  take.board = 4;
  Pose p;
  Vec3 was[3][2];
  float worst[3] = {}, least = 1, most = 0;
  for (int n = 0; n < (kFrames - 1) * 8; ++n) {
    CHECK(take.At(n / 480.0, p));
    // A shoulder, the wrist, and the middle of the board.
    const Vec3 now[3] = {put(put({0, 1, 0}, p.parts[1]), p.parts[0]), put(put(wrist, p.parts[2]), p.parts[0]), put({}, p.parts[4])};
    for (int k = 0; k < 3; ++k) {
      if (n > 1) worst[k] = std::max(worst[k], Length(now[k] - was[k][0] * 2 + was[k][1]));
      if (n && !k) least = std::min(least, Length(now[0] - was[0][0])), most = std::max(most, Length(now[0] - was[0][0]));
      was[k][1] = was[k][0], was[k][0] = now[k];
    }
    const float off = Length(put(axle, p.parts[5]) - axle);
    CHECK(off < 0.001f);  // the wheel stays on its board
  }
  for (const float w : worst) CHECK(w < 0.0005f);
  CHECK(least > 0.22f / 8 * 0.88f && most < 0.22f / 8 * 1.12f);  // he does not stop, and does not rush after
  // Half a turn of the board does not show at all.
  Pose q;
  take.At((kHalfTurn + 0.49) / 60, p), take.At((kHalfTurn + 0.53) / 60, q);
  CHECK(Near(put({0, 0, 0.4f}, p.parts[4]), put({0, 0, 0.4f}, q.parts[4]), 0.02f));
  // A frame that only took less time than the others is not one that he stopped for.
  Take even;
  even.board = 1;
  double when = 0;
  for (int i = 0; i < 40; ++i) {
    p.parts = {place(0, 0, {static_cast<float>(when) * 10, 0, 0}), place(0, 0, {static_cast<float>(when) * 10, 0, 0})};
    CHECK(even.Add(when, p));
    when += i == 20 ? 1 / 120.0 : 1 / 60.0;
  }
  for (double t = 0; t < 0.6; t += 0.002) CHECK(even.At(t, p) && Near(p.root().x, static_cast<float>(t) * 10));
  // Someone who waited for a long time does not start before he starts.
  Cast cast;
  const std::size_t who = cast.Enter({1, 2, 3, 4, 0, Role::Person});
  for (int i = 0; i < 700; ++i) {
    const Matrix m = place(0, 0, {std::max(0, i - 600) * 0.03f, 0, 0});
    cast.Add(who, i / 60.0, &m);
  }
  std::string file;
  cast.Save(file);
  Cast again;
  CHECK(again.Load(file.data(), file.size()));
  std::vector<Matrix> pose;
  float last = 0, step = 0;
  for (int n = 0; n < 690 * 8; ++n) {
    CHECK(again.At(who, n / 480.0, pose));
    const float at = pose[0].m[9];
    if (n < 598 * 8) CHECK(at == 0.f);
    CHECK(std::fabs(at - last - step) < 0.0005f);
    step = at - last, last = at;
  }
  CHECK(Near(last, (689.875f - 600) * 0.03f));
}

int main(int count, char** words) {
  if (count == 4 && std::string(words[1]) == "take") return TryTake(words[2], std::atoi(words[3]));
  if (count == 4 && std::string(words[1]) == "shaders") return TryShaders(words[2], words[3]);
  const std::uint32_t nonsense[8] = {0x07230203, 0x10000, 0, 9, 0, 0, 0xFFFF0005, 1};
  CHECK(MeasureShadows(nonsense, 8).empty() && MeasureShadows(nonsense, 0).empty() && MeasureShadows(nonsense + 1, 7).empty());
  TestLook();
  TestHistory();
  TestQuality();
  TestInflate();
  TestSpan();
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

  // Takes: what moves evenly is where it was recorded and evenly between, the same every time, and safe against bad files.
  Take take;
  Pose pose, back;
  CHECK(!take.At(0, back) && !take.Add(0, pose));
  pose.parts.resize(3);
  take.skeleton = 77;
  for (int i = 0; i < 100; ++i) {
    for (int k = 0; k < 12; ++k) pose.parts[0].m[k] = i * 0.15f + k, pose.parts[2].m[k] = i * -0.1f + k;
    pose.eye = {i * 0.25f, 0, 0};
    pose.view = ToBasis(Angles{i * 0.05f, 0, 0});
    pose.fov = 60 + i * 0.1f;
    CHECK(take.Add(i / 60.0, pose));
  }
  CHECK(!take.Add(1.0, pose) && take.frames() == 100 && Near(static_cast<float>(take.length()), 1.65f));
  CHECK(take.At(take.time(40), back) && Near(back.parts[0].m[3], 40 * 0.15f + 3) && Near(back.parts[2].m[0], 40 * -0.1f) && Near(back.eye.x, 10));
  CHECK(take.At(40.5 / 60, back) && Near(back.parts[0].m[0], 6.075f) && Near(ToAngles(back.view).yaw, 2.025f));
  CHECK(take.At(-1, back) && Near(back.parts[0].m[0], 0) && take.At(50, back) && Near(back.parts[0].m[0], 99 * 0.15f));
  pose.parts.resize(4), CHECK(!take.Add(9, pose));
  const auto file = std::filesystem::temp_directory_path() / "dolly_tests.take";
  Take other;
  CHECK(take.Save(file, problem) && other.Load(file, problem) && other.frames() == 100 && other.skeleton == 77);
  // A file that says it lasts for years.
  {
    const double years = 1e9;
    std::fstream(file, std::ios::binary | std::ios::in | std::ios::out).seekp(24 + 99 * 8).write(reinterpret_cast<const char*>(&years), 8);
    Take::Label label;
    CHECK(!other.Load(file, problem) && !problem.empty() && other.frames() == 100 && !Take::Peek(file, label));
  }
  for (int run = 0; run < 10; ++run)
    for (double t = 0; t < 1.7; t += 0.0071) {
      Pose a, b;
      take.At(t, a), other.At(t, b);
      CHECK(!std::memcmp(a.parts.data(), b.parts.data(), 3 * sizeof(Matrix)) && a.fov == b.fov);
    }
  // A body that turns by itself is blended, one that only gets another base stays where it is, and an impossible turn is a cut.
  {
    const auto body = [](float yaw, float bones) {
      std::vector<Matrix> out(6);
      const auto turned = [](float by, Vec3 at) { return Matrix{{std::cos(by), 0, -std::sin(by), 0, 1, 0, std::sin(by), 0, std::cos(by), at.x, at.y, at.z}}; };
      out[0] = turned(yaw, {5, 0, 5});
      for (int i = 1; i < 6; ++i) out[i] = turned(bones, {std::cos(bones) * 0.2f * i, 0.3f * i, -std::sin(bones) * 0.2f * i});
      return out;
    };
    const auto facing = [](const Matrix& m) { return std::atan2(-m.m[2], m.m[0]); };
    std::vector<Matrix> mid(6);
    const auto between = [&](const std::vector<Matrix>& a, const std::vector<Matrix>& b, float t, double seconds) {
      SmoothBody({{}, {a.data(), a[0], 0}, {b.data(), b[0], seconds}, {}}, 6, t, nullptr, mid.data());
    };
    const std::vector<Matrix> still = body(0, 0), spun = body(0.2f, 0), stance = body(3, -3);
    between(still, spun, 0.5f, 1 / 60.0);
    CHECK(Near(facing(mid[0]), 0.1f) && Near(mid[5].m[9], 1.f, 0.01f));
    between(still, stance, 0.25f, 1 / 60.0);
    CHECK(std::fabs(std::sin(facing(mid[0]) + facing(mid[4]))) < 0.001f && Near(Length({mid[4].m[9], 0, mid[4].m[11]}), 0.8f));
    const std::vector<Matrix> cut = body(2, 0);
    between(still, cut, 0.25f, 1 / 60.0);
    CHECK(Near(facing(mid[0]), 0.f));
    between(still, cut, 0.25f, 0.1);
    CHECK(Near(facing(mid[0]), 0.5f, 0.1f));
  }
  TestSmooth();
  // Everyone else goes into the same file. They come and go, stand still for nothing, and are where they were to a millimetre.
  {
    Take full = take;
    full.peopled = true;
    full.place = "Z_Houses", full.skater = 0xD32209F9;
    Actor walker{11, 22, 33, 44, 2, Role::Person};
    const std::size_t one = full.cast.Enter(walker), other_one = full.cast.Enter({5, 6, 7, 0, 0, Role::Car});
    const auto place = [](float yaw, Vec3 v) {
      const Basis b = ToBasis(Angles{yaw, 0.1f, 0});
      return Matrix{{b.right.x, b.right.y, b.right.z, b.up.x, b.up.y, b.up.z, b.back.x, b.back.y, b.back.z, v.x, v.y, v.z}};
    };
    const auto walking = [&](float t) { return std::vector<Matrix>{place(t, {100 + t, 2, 3}), place(-t, {0, 1 + t / 9, 0}), place(2 * t, {0.4f, 1.5f, t / 5})}; };
    for (int i = 0; i <= 60; ++i) full.cast.Add(one, 0.2 + i / 30.0, walking(i / 30.f).data());
    const std::size_t walked = full.cast.bytes();
    for (int i = 61; i < 6000; ++i) full.cast.Add(one, 0.2 + i / 30.0, walking(2).data());
    CHECK(full.cast.bytes() < walked + 80);
    std::vector<Matrix> broken = walking(1);
    broken[2].m[4] = std::nanf("");
    full.cast.Add(one, 200.5, broken.data());
    CHECK(full.cast.bytes() < walked + 80);
    full.cast.Away(one, 201);
    full.cast.Add(one, 210, walking(0.5f).data());
    const Matrix car = place(1, {7, 8, 9});
    full.cast.Add(other_one, 0, &car);
    Take reread;
    CHECK(full.Save(file, problem) && reread.Load(file, problem) && reread.peopled && reread.place == "Z_Houses" && reread.skater == 0xD32209F9 && reread.cast.size() == 2 && reread.cast.actor(0) == walker && reread.frames() == 100);
    std::vector<Matrix> got;
    CHECK(!reread.cast.At(one, 0.1, got) && !reread.cast.At(one, 205, got) && reread.cast.At(one, 211, got) && reread.cast.At(other_one, 50, got) && got.size() == 1 && got[0].m[9] == 7.f);
    for (const float t : {0.f, 0.71f, 1.013f, 2.f, 90.f}) {
      CHECK(reread.cast.At(one, 0.2 + t, got) && got.size() == 3);
      const std::vector<Matrix> want = walking(std::min(t, 2.f));
      for (int n = 0; n < 3 && got.size() == 3; ++n)
        for (int k = 0; k < 12; ++k) CHECK(std::fabs(got[n].m[k] - want[n].m[k]) < (t == 2 ? 0.012f : 0.001f));  // he comes to a stop there, and not at once
    }
    std::filesystem::resize_file(file, std::filesystem::file_size(file) - 1);
    CHECK(!reread.Load(file, problem) && reread.cast.size() == 2);
    CHECK(take.Save(file, problem) && reread.Load(file, problem) && !reread.peopled && reread.cast.empty());
  }
  std::filesystem::resize_file(file, std::filesystem::file_size(file) - 4);
  CHECK(!other.Load(file, problem) && !problem.empty() && other.frames() == 100);
  CHECK(!other.Load(file.parent_path() / "no such file", problem) && other.frames() == 100);
  std::filesystem::remove(file);

  // The game turns the skater's base half round in one frame and turns every bone back, so nothing is seen of it. Halfway
  // between those two frames he has to be whole, and where he was.
  {
    const auto part = [](float yaw, float pitch, Vec3 at) {
      const Basis b = ToBasis(Angles{yaw, pitch, 0});
      return Matrix{{b.right.x, b.right.y, b.right.z, b.up.x, b.up.y, b.up.z, b.back.x, b.back.y, b.back.z, at.x, at.y, at.z}};
    };
    const auto in_world = [](const Pose& p, int bone) {
      const float *r = p.parts[0].m, *v = p.parts[bone].m + 9;
      return Vec3{v[0] * r[0] + v[1] * r[3] + v[2] * r[6] + r[9], v[0] * r[1] + v[1] * r[4] + v[2] * r[7] + r[10], v[0] * r[2] + v[1] * r[5] + v[2] * r[8] + r[11]};
    };
    Pose a, b, half;
    a.parts = {part(0.3f, 0, {10, 0, 5}), part(0, 0.2f, {0.4f, 1, 0.3f}), part(1, 0, {-0.5f, 1.5f, 0.2f}), part(0, 0, {0, 0.1f, 0})};
    b.parts = {part(0.3f + kPi, 0, {10.2f, 0, 5}), part(kPi, 0.2f, {-0.4f, 1, -0.3f}), part(1 + kPi, 0, {0.5f, 1.5f, -0.2f}), part(kPi, 0, {0, 0.1f, 0})};
    Take flip;
    CHECK(flip.Add(0, a) && flip.Add(1 / 60.0, b) && flip.At(0.5 / 60, half));
    for (int bone = 1; bone < 4; ++bone) CHECK(Near(in_world(half, bone), (in_world(a, bone) + in_world(b, bone)) * 0.5f));
    for (const Matrix& m : half.parts)
      for (int r = 0; r < 3; ++r) CHECK(Near(Length({m.m[r * 3], m.m[r * 3 + 1], m.m[r * 3 + 2]}), 1));
    // Put somewhere else after a fall, or the camera cutting: nothing in between belongs on screen.
    Pose far = b;
    for (float* v : {&far.parts[0].m[9], &far.eye.x}) *v += 9;
    Take cut;
    CHECK(cut.Add(0, b) && cut.Add(1 / 60.0, far) && cut.At(0.4 / 60, half) && Near(half.parts[0].m[9], b.parts[0].m[9]) && half.eye.x == b.eye.x);
    CHECK(cut.At(0.6 / 60, half) && Near(half.parts[0].m[9], far.parts[0].m[9]) && half.eye.x == far.eye.x);
  }

  std::printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
  return g_failed != 0;
}
