#pragma once
// The game paints the shadows of its sun into two small pictures, 1024 and 512 across. Here they are painted into larger ones instead.
#include <vulkan/vulkan_core.h>

#include <string>

namespace dolly::shadows {
void Set(int times);  // 1: the game's own size
int Working();        // how many are painted larger right now
bool Stuck();         // Dolly came too late to find where the game keeps them

bool Install();
void Stop();     // gives the game its own back; waits for a picture to be shown
void Restore();  // the hooks; after Stop

// From the hooks the depth is found with.
bool Begin(VkCommandBuffer commands, const VkRenderPassBeginInfo* info, VkSubpassContents contents);  // true: it has begun the pass itself
void Barrier(VkCommandBuffer commands, VkPipelineStageFlags from, VkPipelineStageFlags to, std::uint32_t count, const VkImageMemoryBarrier* images);

// On the presenting thread.
void Present(VkPhysicalDevice gpu, VkDevice device, VkQueue queue);
void Drop(bool idle);
std::string Describe();
}  // namespace dolly::shadows
