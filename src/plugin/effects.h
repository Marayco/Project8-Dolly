#pragma once
// Focus, colour and film effects, drawn on the picture before Dolly's own menu.
#include <memory>
#include <string>

#include "core/look.h"
#include "plugin/vulkan.h"

namespace dolly::effects {
struct Settings {
  bool active = false;       // something is to be drawn at all
  bool focus = false;        // with depth of field
  bool fog = false;          // as the look's world has it
  Look look;
  float fov = 60;            // horizontal degrees
  float distance = 5;        // of what is sharp, metres along the view
  float near_plane = 0.1f, far_plane = 1000;
  float seed = 0;            // moves the grain
};
void Set(const Settings& settings);         // from the title's thread
void SetLut(std::shared_ptr<const Lut> lut);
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
void DropSized();  // the picture's size is about to change; nothing of Dolly's is still being drawn
void Drop(bool idle);  // idle: the game has nothing on its way that uses the depth picture
#ifdef DOLLY_DEV
std::string DepthsSeen(int only);  // of the last frame; and keep only the one with this number, or -1
bool DepthPicture(VkImage& image, VkExtent2D& size);
#endif
}  // namespace dolly::effects
