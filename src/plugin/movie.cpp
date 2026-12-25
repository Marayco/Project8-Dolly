#include "plugin/movie.h"

#include <windows.h>
#include <codecapi.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace dolly {
using Microsoft::WRL::ComPtr;

struct Movie::Inside {
  std::filesystem::path to;
  bool pictures = false, com = false, media = false;
  int width = 0, height = 0, source_width = 0, fps = 60;
  std::uint64_t count = 0;
  ComPtr<IMFSinkWriter> writer;
  DWORD stream = 0;
  ComPtr<IWICImagingFactory> images;
};

Movie::Movie() : in_(std::make_unique<Inside>()) {}
Movie::~Movie() {
  std::string ignored;
  Close(ignored);
}

bool Movie::Open(const std::filesystem::path& to, bool pictures, int width, int height, int fps, std::string& problem) {
  Inside& m = *in_;
  m.to = to, m.pictures = pictures, m.source_width = width, m.width = width & ~1, m.height = height & ~1, m.fps = fps, m.count = 0;
  m.com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
  std::error_code error;
  std::filesystem::create_directories(pictures ? to : to.parent_path(), error);
  if (error) return problem = "The folder for it could not be made.", false;
  // Asked before anything else, because Windows Security can keep a program out of the Videos folder, and no later error says so.
  const std::filesystem::path trial = pictures ? to / L"dolly.part" : std::filesystem::path(to) += L".part";
  const HANDLE file = CreateFileW(trial.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
  if (file == INVALID_HANDLE_VALUE) return problem = "Dolly may not write to the folder for videos. Windows Security may be blocking it, or the disk is full.", false;
  CloseHandle(file);
  if (pictures) {
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m.images)))) return true;
    return problem = "Windows cannot write PNG files here.", false;
  }
  // Loaded late, so that Dolly still starts on a Windows without them.
  if (!LoadLibraryW(L"mfplat.dll") || !LoadLibraryW(L"mfreadwrite.dll")) return problem = "This Windows has no Media Feature Pack, so it cannot write MP4. Save as pictures instead.", false;
  m.media = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
  ComPtr<IMFAttributes> options;
  ComPtr<IMFMediaType> out, in;
  const auto shape = [&](IMFMediaType* t, const GUID& kind) {
    return SUCCEEDED(t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video)) && SUCCEEDED(t->SetGUID(MF_MT_SUBTYPE, kind)) &&
           SUCCEEDED(t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive)) && SUCCEEDED(MFSetAttributeSize(t, MF_MT_FRAME_SIZE, m.width, m.height)) &&
           SUCCEEDED(MFSetAttributeRatio(t, MF_MT_FRAME_RATE, fps, 1)) && SUCCEEDED(MFSetAttributeRatio(t, MF_MT_PIXEL_ASPECT_RATIO, 1, 1)) &&
           SUCCEEDED(t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709)) && SUCCEEDED(t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709)) &&
           SUCCEEDED(t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709)) && SUCCEEDED(t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
  };
  const auto rate = static_cast<UINT32>(std::clamp(0.35 * m.width * m.height * fps, 20e6, 150e6));
  // The graphics card's own encoder when it will, or the one that comes with Windows. H.264 plays everywhere, but it ends at about
  // 4K with 60 pictures a second; for more than that there is HEVC.
  struct Way {
    BOOL card;
    const GUID& kind;
    UINT32 profile;
  };
  for (const auto& [card, kind, profile] : {Way{TRUE, MFVideoFormat_H264, eAVEncH264VProfile_High}, Way{FALSE, MFVideoFormat_H264, eAVEncH264VProfile_High}, Way{TRUE, MFVideoFormat_HEVC, eAVEncH265VProfile_Main_420_8}}) {
    options.Reset(), out.Reset(), in.Reset(), m.writer.Reset();
    if (m.media && SUCCEEDED(MFCreateAttributes(&options, 3)) && SUCCEEDED(options->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, card)) &&
        SUCCEEDED(options->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE)) && SUCCEEDED(MFCreateSinkWriterFromURL(to.c_str(), nullptr, options.Get(), &m.writer)) &&
        SUCCEEDED(MFCreateMediaType(&out)) && shape(out.Get(), kind) && SUCCEEDED(out->SetUINT32(MF_MT_AVG_BITRATE, rate)) &&
        SUCCEEDED(out->SetUINT32(MF_MT_MPEG2_PROFILE, profile)) && SUCCEEDED(m.writer->AddStream(out.Get(), &m.stream)) &&
        SUCCEEDED(MFCreateMediaType(&in)) && shape(in.Get(), MFVideoFormat_NV12) && SUCCEEDED(m.writer->SetInputMediaType(m.stream, in.Get(), nullptr)) &&
        SUCCEEDED(m.writer->BeginWriting()))
      return true;
  }
  m.writer.Reset();
  return problem = "This PC cannot make a movie of that size and speed. Choose fewer pictures a second, a smaller size, or save as pictures.", false;
}

namespace {
// Colour as HD video keeps it: BT.709, 16 to 235, with colour at half the size.
void ToVideo(const std::uint8_t* bgra, int source_width, int width, int height, std::uint8_t* out) {
  std::uint8_t* const colour = out + static_cast<std::size_t>(width) * height;
  for (int y = 0; y < height; ++y) {
    const std::uint8_t* p = bgra + static_cast<std::size_t>(y) * source_width * 4;
    std::uint8_t* const line = out + static_cast<std::size_t>(y) * width;
    // 0.2126, 0.7152 and 0.0722 of 219/255, in 1/65536
    for (int x = 0; x < width; ++x, p += 4) line[x] = static_cast<std::uint8_t>((p[2] * 11966 + p[1] * 40254 + p[0] * 4064 + (16 << 16) + 32768) >> 16);
  }
  for (int y = 0; y < height; y += 2) {
    const std::uint8_t *a = bgra + static_cast<std::size_t>(y) * source_width * 4, *b = a + static_cast<std::size_t>(source_width) * 4;
    std::uint8_t* const line = colour + static_cast<std::size_t>(y / 2) * width;
    for (int x = 0; x < width; x += 2, a += 8, b += 8) {
      const int blue = a[0] + a[4] + b[0] + b[4], green = a[1] + a[5] + b[1] + b[5], red = a[2] + a[6] + b[2] + b[6];
      line[x] = static_cast<std::uint8_t>((red * -6596 + green * -22188 + blue * 28784 + (128 << 18) + (1 << 17)) >> 18);
      line[x + 1] = static_cast<std::uint8_t>((red * 28784 + green * -26145 + blue * -2639 + (128 << 18) + (1 << 17)) >> 18);
    }
  }
}
}  // namespace

bool WritePicture(const std::filesystem::path& to, const std::uint8_t* bgra, int source_width, int width, int height, std::string& problem) {
  ComPtr<IWICImagingFactory> images;
  ComPtr<IWICStream> file;
  ComPtr<IWICBitmapEncoder> encoder;
  ComPtr<IWICBitmapFrameEncode> frame;
  ComPtr<IWICBitmap> picture;
  ComPtr<IWICFormatConverter> plain;
  WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
  const UINT row = static_cast<UINT>(source_width) * 4;
  if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&images))) && SUCCEEDED(images->CreateStream(&file)) && SUCCEEDED(file->InitializeFromFilename(to.c_str(), GENERIC_WRITE)) &&
      SUCCEEDED(images->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) && SUCCEEDED(encoder->Initialize(file.Get(), WICBitmapEncoderNoCache)) &&
      SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) && SUCCEEDED(frame->SetSize(width, height)) &&
      SUCCEEDED(frame->SetPixelFormat(&format)) &&
      SUCCEEDED(images->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppBGR, row, row * height, const_cast<BYTE*>(bgra), &picture)) &&
      SUCCEEDED(images->CreateFormatConverter(&plain)) && SUCCEEDED(plain->Initialize(picture.Get(), format, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)) &&
      SUCCEEDED(frame->WriteSource(plain.Get(), nullptr)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(encoder->Commit()))
    return true;
  return problem = "A picture could not be written. Windows Security may be blocking the folder, or the disk is full.", false;
}

bool Movie::Add(const std::uint8_t* bgra, std::string& problem) {
  Inside& m = *in_;
  const std::uint64_t n = m.count++;
  if (m.pictures) {
    wchar_t name[32];
    swprintf_s(name, L"%06llu.png", n + 1);
    return WritePicture(m.to / name, bgra, m.source_width, m.width, m.height, problem);
  }
  const DWORD bytes = static_cast<DWORD>(m.width) * m.height * 3 / 2;
  ComPtr<IMFMediaBuffer> buffer;
  ComPtr<IMFSample> sample;
  BYTE* at = nullptr;
  if (!m.writer || FAILED(MFCreateMemoryBuffer(bytes, &buffer)) || FAILED(buffer->Lock(&at, nullptr, nullptr))) return problem = "There is not enough memory for the movie.", false;
  ToVideo(bgra, m.source_width, m.width, m.height, at);
  buffer->Unlock();
  // Times are counted in ten-millionths of a second; from the start each time, so they do not drift.
  const LONGLONG start = static_cast<LONGLONG>(n * 10'000'000 / m.fps), end = static_cast<LONGLONG>((n + 1) * 10'000'000 / m.fps);
  if (SUCCEEDED(buffer->SetCurrentLength(bytes)) && SUCCEEDED(MFCreateSample(&sample)) && SUCCEEDED(sample->AddBuffer(buffer.Get())) && SUCCEEDED(sample->SetSampleTime(start)) &&
      SUCCEEDED(sample->SetSampleDuration(end - start)) && SUCCEEDED(m.writer->WriteSample(m.stream, sample.Get())))
    return true;
  return problem = "The movie could not be written. Is the disk full?", false;
}

bool Movie::Close(std::string& problem) {
  Inside& m = *in_;
  const bool ok = !m.writer || !m.count || SUCCEEDED(m.writer->Finalize());
  if (!ok) problem = "The movie could not be finished. Is the disk full?";
  m.writer.Reset();
  m.images.Reset();
  if (m.media) MFShutdown();
  if (m.com) CoUninitialize();
  m.media = m.com = false;
  return ok;
}

namespace {
const std::array<float, 256>& Light() {
  static const std::array<float, 256> table = [] {
    std::array<float, 256> t;
    for (int i = 0; i < 256; ++i) t[i] = std::pow(i / 255.f, 2.2f);
    return t;
  }();
  return table;
}
}  // namespace

void Exposure::Add(const std::uint8_t* bgra, std::size_t bytes) {
  const auto& light = Light();
  if (!count_++) light_.assign(bytes / 4 * 3, 0.f);
  float* out = light_.data();
  for (std::size_t i = 0; i + 3 < bytes; i += 4, out += 3) out[0] += light[bgra[i]], out[1] += light[bgra[i + 1]], out[2] += light[bgra[i + 2]];
}
void Exposure::Finish(std::vector<std::uint8_t>& bgra) {
  // The square root first, so that the table is fine enough in the dark.
  static const std::vector<std::uint8_t> table = [] {
    std::vector<std::uint8_t> t(4097);
    for (int i = 0; i <= 4096; ++i) t[i] = static_cast<std::uint8_t>(std::pow(i / 4096.f, 2 / 2.2f) * 255 + 0.5f);
    return t;
  }();
  bgra.resize(light_.size() / 3 * 4);
  const float share = 1.f / std::max(count_, 1);
  for (std::size_t i = 0, o = 0; i < light_.size(); i += 3, o += 4) {
    for (int c = 0; c < 3; ++c) bgra[o + c] = table[static_cast<int>(std::sqrt(std::min(light_[i + c] * share, 1.f)) * 4096 + 0.5f)];
    bgra[o + 3] = 255;
  }
  count_ = 0;
}
}  // namespace dolly
