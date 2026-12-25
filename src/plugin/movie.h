#pragma once
// Writes finished pictures to an MP4 file or as numbered PNG files. Knows nothing about the game.
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace dolly {
class Movie {
 public:
  Movie();
  ~Movie();  // closes; what is not finished stays as it is
  // An odd width or height loses its last line, because MP4 needs even ones. fps: pictures a second.
  bool Open(const std::filesystem::path& to, bool pictures, int width, int height, int fps, std::string& problem);
  bool Add(const std::uint8_t* bgra, std::string& problem);  // rows of the whole width given to Open
  bool Close(std::string& problem);

 private:
  struct Inside;
  std::unique_ptr<Inside> in_;
};

// One picture as a PNG file. Windows' COM has to be started on this thread.
bool WritePicture(const std::filesystem::path& to, const std::uint8_t* bgra, int source_width, int width, int height, std::string& problem);

// Adds up moments of one picture as light, for motion blur.
class Exposure {
 public:
  void Add(const std::uint8_t* bgra, std::size_t bytes);
  int count() const { return count_; }
  void Finish(std::vector<std::uint8_t>& bgra);  // and starts the next one

 private:
  std::vector<float> light_;
  int count_ = 0;
};
}  // namespace dolly
