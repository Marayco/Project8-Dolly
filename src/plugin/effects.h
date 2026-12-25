#pragma once
// Focus, colour and film effects, drawn on the picture before Dolly's own menu.
#include <functional>
#include <memory>
#include <string>

#include "core/look.h"
#include "plugin/vulkan.h"

namespace dolly::effects {
struct Settings {
  bool active = false;       // something is to be drawn at all
  bool focus = false;        // with depth of field
  bool fog = false;          // as the look's world has it
  float shaded = 0;          // how much shade in the corners
  float bounce = 0;          // light that comes back from what is close by
  float crisp = 0;           // sharpening
  float clean = 0;           // takes the steps out of even colours
  bool smooth = false;       // the steps along edges
  float sun_x = 0, sun_y = 0, sun = 0;  // where it is in the picture, and how much of it is in front of the camera, 0 to 1
  Look look;
  float fov = 60;            // horizontal degrees
  float distance = 5;        // of what is sharp, metres along the view
  float near_plane = 0.1f, far_plane = 1000;
  float seed = 0;            // moves the grain
};
void Set(const Settings& settings);         // from the title's thread
void SetLut(std::shared_ptr<const Lut> lut);
void SetScreen(int width, int height);     // of the window, so that a bigger picture is made smaller evenly
void SetSlant(int sharp);                   // textures seen at a slant, 2 for sharper than that; for samplers the game makes from now on
int Slanted();                              // how many were made that way
void KeepBig(bool on);                      // the game's picture at its own size is wanted for a file
bool DepthSeen();                           // the game's depth reaches Dolly, so there can be focus and fog

bool Install();  // the places where the game's depth is found
void Restore();

// On the presenting thread.
struct Target {
  VkPhysicalDevice gpu;
  VkDevice device;
  VkQueue queue;
  VkFormat format;
  VkExtent2D size;
  VkRenderPass pass;  // draws on the finished picture
};
bool Wanted();
bool Record(const Target& target, VkCommandBuffer commands, VkImage image, VkFramebuffer frame);  // false when nothing was recorded
// A picture several times as large as the window takes a while, and Windows takes the graphics card away from whoever keeps it busy
// for two seconds. So it is handed over in small pieces: this sends off what was recorded and gives an empty buffer to go on with.
using Next = std::function<VkCommandBuffer(VkCommandBuffer done)>;
VkImage RecordBig(const Target& target, VkCommandBuffer& commands, VkExtent2D& size, const Next& next);  // to copy from; nothing while there is none
void Tend(VkQueue queue);  // once a picture
void DropSized();  // the picture's size is about to change; nothing of Dolly's is still being drawn
void Drop(bool idle);  // idle: the game has nothing on its way that uses the depth picture
#ifdef DOLLY_DEV
std::string DepthsSeen(int only);  // of the last frame; and keep only the one with this number, or -1
bool DepthPicture(VkImage& image, VkExtent2D& size);
#endif
}  // namespace dolly::effects
