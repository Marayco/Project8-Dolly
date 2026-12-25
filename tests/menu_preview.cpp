// menu_preview <game data folder> <picture.bmp behind the menu> <out.bmp> <scene>: Dolly's menu drawn in software over a picture.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <windows.h>
#undef DrawText

#include "imgui.h"
#include "plugin/camera.h"
#include "plugin/director.h"
#include "plugin/effects.h"
#include "plugin/exporter.h"
#include "plugin/looks.h"
#include "plugin/quality.h"
#include "ui/art.h"
#include "ui/menu.h"
#include "ui/style.h"

static dolly::Path g_path;
static dolly::director::Status g_status;
static dolly::camera::Shot g_shot;
static bool g_free = true;
namespace dolly::camera {
bool Free() { return g_free; }
Shot Current() { return g_shot; }
void Place(const Shot& s) { g_shot = s; }
}  // namespace dolly::camera
namespace dolly::director {
Status Get() { return g_status; }
Take::Label About(const std::string& take) { return take == "take 1" ? Take::Label{74.8, ""} : take == "school rail" ? Take::Label{12.3, "School"} : Take::Label{41, "Slums"}; }
std::string Spoken(std::string place) { return place; }
std::vector<std::string> Names(const char* folder) {
  if (folder[0] == 't') return {"school rail", "slums long line", "take 1"};
  return {"low chase", "path 1"};
}
}  // namespace dolly::director

static dolly::Look g_look;
namespace dolly::looks {
const Look& Get() { return g_look; }
float FocusNow() { return 4; }
}  // namespace dolly::looks
namespace dolly::exporter {
static Settings g_settings{60, 1, false, 0, true};
static Status g_now;
const Settings& Get() { return g_settings; }
Status Now() { return g_now; }
int Pictures() { return g_status.frames ? 630 : 0; }
}  // namespace dolly::exporter
namespace dolly::quality {
static Quality g_quality = kPreset[2].quality;
const Quality& Get() { return g_quality; }
bool NeedsRestart() { return true; }
bool ShadowsStuck() { return false; }
}  // namespace dolly::quality
namespace dolly::effects {
bool DepthSeen() { return true; }
}  // namespace dolly::effects

struct Image {
  int width = 0, height = 0;
  std::vector<std::uint8_t> pixels;  // BGR, top row first
};
static Image ReadBmp(const char* file) {
  std::ifstream in(file, std::ios::binary);
  const std::vector<std::uint8_t> b{std::istreambuf_iterator<char>(in), {}};
  Image i;
  std::int32_t start, w, h;
  std::memcpy(&start, &b.at(10), 4), std::memcpy(&w, &b.at(18), 4), std::memcpy(&h, &b.at(22), 4);
  i.width = w, i.height = h;
  const int row = (w * 3 + 3) & ~3;
  for (int y = 0; y < h; ++y) i.pixels.insert(i.pixels.end(), b.begin() + start + (h - 1 - y) * row, b.begin() + start + (h - 1 - y) * row + w * 3);
  return i;
}
static void WriteBmp(const char* file, const Image& i) {
  const int row = (i.width * 3 + 3) & ~3;
  std::vector<std::uint8_t> b(54 + static_cast<std::size_t>(row) * i.height);
  const auto put = [&](int at, std::int32_t v) { std::memcpy(&b[at], &v, 4); };
  b[0] = 'B', b[1] = 'M', put(2, static_cast<std::int32_t>(b.size())), put(10, 54), put(14, 40), put(18, i.width), put(22, i.height), b[26] = 1, b[28] = 24;
  for (int y = 0; y < i.height; ++y) std::memcpy(&b[54 + static_cast<std::size_t>(i.height - 1 - y) * row], &i.pixels[static_cast<std::size_t>(y) * i.width * 3], i.width * 3);
  std::ofstream(file, std::ios::binary).write(reinterpret_cast<char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

static void Draw(Image& out, const ImDrawData* data) {
  const ImTextureData* t = ImGui::GetIO().Fonts->TexData;
  const auto texel = [&](int x, int y, int k) {
    const auto* p = t->Pixels + (static_cast<std::size_t>(std::clamp(y, 0, t->Height - 1)) * t->Width + std::clamp(x, 0, t->Width - 1)) * 4;
    return static_cast<float>(p[k]);
  };
  for (const ImDrawList* list : data->CmdLists)
    for (const ImDrawCmd& c : list->CmdBuffer) {
      const int cx0 = std::max(0, static_cast<int>(c.ClipRect.x)), cy0 = std::max(0, static_cast<int>(c.ClipRect.y)), cx1 = std::min(out.width, static_cast<int>(c.ClipRect.z)),
                cy1 = std::min(out.height, static_cast<int>(c.ClipRect.w));
      for (unsigned i = 0; i < c.ElemCount; i += 3) {
        const ImDrawVert* v[3];
        for (int k = 0; k < 3; ++k) v[k] = &list->VtxBuffer[c.VtxOffset + list->IdxBuffer[c.IdxOffset + i + k]];
        float area = (v[1]->pos.x - v[0]->pos.x) * (v[2]->pos.y - v[0]->pos.y) - (v[2]->pos.x - v[0]->pos.x) * (v[1]->pos.y - v[0]->pos.y);
        if (area == 0) continue;
        if (area < 0) std::swap(v[1], v[2]), area = -area;
        const auto [lx, hx] = std::minmax({v[0]->pos.x, v[1]->pos.x, v[2]->pos.x});
        const auto [ly, hy] = std::minmax({v[0]->pos.y, v[1]->pos.y, v[2]->pos.y});
        for (int y = std::max(cy0, static_cast<int>(std::floor(ly))); y < std::min<float>(static_cast<float>(cy1), hy); ++y)
          for (int x = std::max(cx0, static_cast<int>(std::floor(lx))); x < std::min<float>(static_cast<float>(cx1), hx); ++x) {
            const float px = x + 0.5f, py = y + 0.5f;
            float w[3];
            bool in = true;
            for (int k = 0; k < 3 && in; ++k) {
              const ImVec2 a = v[(k + 1) % 3]->pos, b = v[(k + 2) % 3]->pos;
              const float e = (b.x - a.x) * (py - a.y) - (b.y - a.y) * (px - a.x);
              const bool top_left = (a.y == b.y && b.x > a.x) || b.y < a.y;
              in = e > 0 || (e == 0 && top_left);
              w[k] = e / area;
            }
            if (!in) continue;
            float u = 0, s = 0, colour[4] = {};
            for (int k = 0; k < 3; ++k) {
              u += w[k] * v[k]->uv.x, s += w[k] * v[k]->uv.y;
              for (int n = 0; n < 4; ++n) colour[n] += w[k] * (v[k]->col >> (8 * n) & 255) / 255.f;
            }
            u = u * t->Width - 0.5f, s = s * t->Height - 0.5f;
            const int ix = static_cast<int>(std::floor(u)), iy = static_cast<int>(std::floor(s));
            const float fx = u - ix, fy = s - iy;
            for (int n = 0; n < 4; ++n)
              colour[n] *= ((texel(ix, iy, n) * (1 - fx) + texel(ix + 1, iy, n) * fx) * (1 - fy) + (texel(ix, iy + 1, n) * (1 - fx) + texel(ix + 1, iy + 1, n) * fx) * fy) / 255.f;
            std::uint8_t* p = &out.pixels[(static_cast<std::size_t>(y) * out.width + x) * 3];
            for (int n = 0; n < 3; ++n) p[2 - n] = static_cast<std::uint8_t>(p[2 - n] * (1 - colour[3]) + 255 * colour[n] * colour[3] + 0.5f);
          }
      }
    }
}

int main(int argc, char** argv) {
  if (argc < 5) return 2;
  const std::string scene = argv[4];
  const auto has = [&](const char* word) { return scene.find(word) != std::string::npos; };
  Image picture = ReadBmp(argv[2]);
  if (!has("noart")) dolly::art::Load(argv[1]);
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures | ImGuiBackendFlags_RendererHasVtxOffset;
  io.DisplaySize = {static_cast<float>(picture.width), static_cast<float>(picture.height)};
  io.DeltaTime = 0.1f;
  dolly::ui::LoadFonts();
  const float g = std::max(0.7f, std::round(picture.height / 1080.f * 8) / 8);
  dolly::ui::ApplyStyle(g);

  g_shot.fov = 81;
  g_shot.angles.roll = 0.12f;
  g_status.path = &g_path;
  if (!has("empty")) {
    g_status.frames = 786, g_status.length = 13.17, g_status.clock = 6.42, g_status.playing = g_status.paused = true;
    for (const double t : {0.8, 4.1, 6.42, 11.3}) g_path.Set({t, {}, {}, 60, dolly::Ease::InOut});
  }
  if (has("long")) g_status.length = 74.84, g_status.frames = 4479, g_status.clock = 42.89;
  if (has("past")) g_path.Set({90, {}, {}, 60, dolly::Ease::InOut});
  if (has("rec")) g_status.recording = true, g_status.playing = g_status.paused = false, g_status.frames = 252, g_status.clock = 4.2;
  dolly::ui::Stage stage;
  stage.open = !has("closed");
  stage.flying = has("fly");
  stage.frozen = has("frozen");
  stage.lobby = has("lobby");
  stage.swap = !has("career");
  stage.skater = has("hawk") ? 2 : stage.lobby ? -1 : 0;
  stage.locked = 0xFFFC0000 & ~(1ull << 23);
  stage.run = [](const std::string& line) {
    std::printf("run: %s\n", line.c_str());
    double t = 0;
    int key = 0;
    if (sscanf_s(line.c_str(), "seek %lf", &t) == 1) g_status.clock = std::min(t, g_status.length);
    if (sscanf_s(line.c_str(), "key move %d %lf", &key, &t) == 2) g_path.Move(static_cast<std::size_t>(key), t);
    return std::string("ok");
  };
  if (has("focus")) g_look.focus = true, g_look.on_skater = false, g_look.distance = 3.2f, g_look.aperture = 2, g_look.exposure = 0.4f, g_look.contrast = 0.2f, g_look.lut = "low chase", g_look.bars = 2.39f;
  if (has("still")) dolly::exporter::g_settings.part = 2;
  if (has("effects")) g_look.bloom = 0.4f, g_look.grain = 0.2f, g_look.vignette = 0.3f, g_look.rays = 0.5f, g_look.lut = "Warm print";
  if (has("exporting")) dolly::exporter::g_now = {true, 214, 630, 48.4, "", ""};
  if (has("palette")) dolly::ui::Do(stage, "palette");
  if (has("say")) dolly::ui::Say("Dolly is ready. Press [@free-camera] to fly the camera");
  if (has("kept")) g_status.recording = true, g_status.playing = false, dolly::ui::Frame(stage), g_status.recording = false, dolly::ui::Frame(stage), Sleep(400);
  // "@x,y" clicks there, "@x,y>X" and "#x,y>X" drag to X with the left and the middle button, "~x,y,n" and "^x,y,n" turn the wheel
  // there, the second with Shift, and "!id" does what that key does. "+x,y" leaves the pointer there.
  struct Deed {
    char kind = 0;
    float x = 0, y = 0, more = 0;
    std::string id;
  };
  std::vector<Deed> clicks;
  for (std::size_t i = 0; (i = scene.find_first_of("@#~^!", i)) != std::string::npos; ++i) {
    Deed e{scene[i]};
    e.id = scene.substr(i + 1, scene.find(' ', i) - i - 1);
    if (e.kind == '!' || sscanf_s(scene.c_str() + i + 1, "%f,%f%*1[>,]%f", &e.x, &e.y, &e.more) >= 2) clicks.push_back(e);
  }
  const auto click = [&](const Deed& e, int frame) {
    const int button = e.kind == '#' ? 2 : 0;
    if (e.kind == '!') return frame == 0 ? dolly::ui::Do(stage, e.id) : static_cast<void>(0);
    if (frame == 0) io.AddMousePosEvent(e.x * g, e.y * g), io.AddKeyEvent(ImGuiMod_Shift, e.kind == '^');
    if (e.kind == '~' || e.kind == '^') return frame == 2 ? io.AddMouseWheelEvent(0, e.more) : static_cast<void>(0);
    if (frame == 2) io.AddMouseButtonEvent(button, true);
    if (frame == 4 && e.more != 0) io.AddMousePosEvent(e.more * g, e.y * g);
    if (frame == 6) io.AddMouseButtonEvent(button, false);
  };
  float hover_x = -1, hover_y = -1;
  if (const auto i = scene.find('+'); i != std::string::npos) (void)sscanf_s(scene.c_str() + i, "+%f,%f", &hover_x, &hover_y);
  const int frames = 12 + static_cast<int>(clicks.size()) * 8 + 8;
  for (int i = 0; i < frames; ++i) {
    const int at = i - 6;
    if (at >= 0 && at / 8 < static_cast<int>(clicks.size())) click(clicks[at / 8], at % 8);
    if (i == frames - 6) io.AddMousePosEvent(hover_x < 0 ? -9999 : hover_x * g, hover_y < 0 ? -9999 : hover_y * g);
    ImGui::NewFrame();
    dolly::ui::Draw(stage, g);
    ImGui::Render();
    for (ImTextureData* t : ImGui::GetPlatformIO().Textures) {
      if (t->Status == ImTextureStatus_WantCreate || t->Status == ImTextureStatus_WantUpdates) t->SetTexID(1), t->SetStatus(ImTextureStatus_OK);
      if (t->Status == ImTextureStatus_WantDestroy) t->SetTexID(ImTextureID_Invalid), t->SetStatus(ImTextureStatus_Destroyed);
    }
  }
  Draw(picture, ImGui::GetDrawData());
  WriteBmp(argv[3], picture);
  std::printf("letters %d, texture %dx%d\n", static_cast<bool>(dolly::art::Letters()), io.Fonts->TexData->Width, io.Fonts->TexData->Height);
}
