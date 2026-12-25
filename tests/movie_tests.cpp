// Writes a short movie and some pictures, reads them back, and checks what is in them. Needs no game.
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include "plugin/movie.h"

using Microsoft::WRL::ComPtr;
static int g_failed = 0;
#define CHECK(...) ((__VA_ARGS__) ? static_cast<void>(0) : (void)(++g_failed, std::printf("line %d: %s\n", __LINE__, #__VA_ARGS__)))

int main() {
  constexpr int w = 1280, h = 720, n = 30;
  const auto folder = std::filesystem::temp_directory_path() / "dolly_movie_tests";
  std::filesystem::remove_all(folder);
  const auto paint = [&](int i) {
    std::vector<std::uint8_t> p(w * h * 4);
    // Left half red, right half grey, and a white bar that moves.
    for (int y = 0; y < h; ++y)
      for (int x = 0; x < w; ++x) {
        std::uint8_t* c = &p[(y * w + x) * 4];
        const bool bar = x / 40 == i;
        c[0] = bar ? 255 : x < w / 2 ? 20 : 128, c[1] = bar ? 255 : x < w / 2 ? 20 : 128, c[2] = bar ? 255 : x < w / 2 ? 200 : 128, c[3] = 255;
      }
    return p;
  };
  std::string problem;
  for (const bool pictures : {false, true}) {
    dolly::Movie m;
    const auto to = folder / (pictures ? "pictures" : "movie.mp4");
    CHECK(m.Open(to, pictures, w, h, 30, problem));
    for (int i = 0; i < (pictures ? 3 : n); ++i) CHECK(m.Add(paint(i).data(), problem));
    CHECK(m.Close(problem));
  }
  if (!problem.empty()) std::printf("problem: %s\n", problem.c_str());
  // As large as the game can draw, at the fastest.
  for (const auto [wide, high, fps] : {std::array{3840, 2160, 60}, std::array{3840, 2160, 120}, std::array{4096, 2304, 60}, std::array{4096, 2304, 120}}) {
    dolly::Movie m;
    const auto to = folder / ("large " + std::to_string(wide) + " " + std::to_string(fps) + ".mp4");
    const std::vector<std::uint8_t> flat(static_cast<std::size_t>(wide) * high * 4, 90);
    std::string why;
    CHECK(m.Open(to, false, wide, high, fps, why));
    const ULONGLONG start = GetTickCount64();
    for (int i = 0; i < 8; ++i) CHECK(m.Add(flat.data(), why));
    CHECK(m.Close(why) && std::filesystem::file_size(to) > 500);
    std::printf("%d x %d at %d: %.0f ms a picture %s\n", wide, high, fps, (GetTickCount64() - start) / 8.0, why.c_str());
    std::error_code ignored;
    if (const char* keep = std::getenv("DOLLY_KEEP_MOVIES")) std::filesystem::copy(to, std::filesystem::path(keep) / to.filename(), ignored);
  }

  (void)CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  (void)MFStartup(MF_VERSION);
  {
    ComPtr<IMFAttributes> options;
    ComPtr<IMFSourceReader> reader;
    ComPtr<IMFMediaType> want, has;
    (void)MFCreateAttributes(&options, 1);
    (void)options->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);
    CHECK(SUCCEEDED(MFCreateSourceReaderFromURL((folder / "movie.mp4").c_str(), options.Get(), &reader)));
    (void)MFCreateMediaType(&want);
    (void)want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    (void)want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
    CHECK(reader && SUCCEEDED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, want.Get())));
    int frames = 0;
    LONGLONG last = -1;
    for (DWORD flags = 0; reader && !(flags & MF_SOURCE_READERF_ENDOFSTREAM);) {
      ComPtr<IMFSample> sample;
      LONGLONG time = 0;
      if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &time, &sample))) break;
      if (!sample) continue;
      CHECK(time > last && std::llabs(time - frames * 10'000'000LL / 30) < 2000);
      last = time;
      ComPtr<IMFMediaBuffer> buffer;
      BYTE* p = nullptr;
      DWORD size = 0;
      (void)sample->ConvertToContiguousBuffer(&buffer);
      (void)buffer->Lock(&p, nullptr, &size);
      const auto near_to = [&](int x, int y, int b, int g, int r) {
        const BYTE* c = p + (y * w + x) * 4;
        const bool ok = std::abs(c[0] - b) < 9 && std::abs(c[1] - g) < 9 && std::abs(c[2] - r) < 9;
        if (!ok) std::printf("frame %d at %d,%d: %d %d %d, not %d %d %d\n", frames, x, y, c[0], c[1], c[2], b, g, r);
        return ok;
      };
      const int bar = frames * 40 + 20;
      CHECK(size >= w * h * 4u && near_to(bar, 300, 255, 255, 255) && (bar > 300 && bar < 420 || near_to(360, 300, 20, 20, 200)) && near_to(1270, 500, 128, 128, 128));
      buffer->Unlock();
      ++frames;
    }
    CHECK(frames == n);
  }
  int files = 0;
  for (const auto& f : std::filesystem::directory_iterator(folder / "pictures")) files += f.file_size() > 1000;
  CHECK(files == 3 && std::filesystem::exists(folder / "pictures" / "000001.png"));
  MFShutdown();
  // A place that cannot be written to is named as such.
  std::filesystem::create_directories(folder / "kept.mp4.part");
  {
    dolly::Movie m;
    problem.clear();
    CHECK(!m.Open(folder / "kept.mp4", false, w, h, 30, problem) && problem.find("may not write") != std::string::npos);
  }

  // Half the time white and half black is half the light, which looks like 186.
  dolly::Exposure e;
  const std::vector<std::uint8_t> white(16, 255), black(16, 0);
  std::vector<std::uint8_t> out;
  e.Add(white.data(), 16), e.Add(black.data(), 16), e.Finish(out);
  CHECK(out.size() == 16 && std::abs(out[0] - 186) <= 1 && out[3] == 255 && e.count() == 0);
  for (int v = 0; v < 256; ++v) {
    const std::vector<std::uint8_t> flat(4, static_cast<std::uint8_t>(v));
    for (int i = 0; i < 8; ++i) e.Add(flat.data(), 4);
    e.Finish(out);
    CHECK(out[0] == v);
  }
  std::filesystem::remove_all(folder);
  std::printf(g_failed ? "%d failed\n" : "all passed\n", g_failed);
  return g_failed != 0;
}
