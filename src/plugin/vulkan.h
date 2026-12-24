#pragma once
// The game keeps its Vulkan functions in a table of its own. Dolly puts itself into a few places of it, and calls the rest directly.
#include <windows.h>

#include <atomic>
#include <cstdint>

#include "vulkan/vulkan.h"

namespace dolly {
// Threads inside one of the detours.
inline std::atomic<int> g_inside{0};
struct Inside {
  Inside() { ++g_inside; }
  ~Inside() { --g_inside; }
};
template <class F>
struct Slot {
  std::atomic<F>* at = nullptr;
  F original = nullptr;
  bool Set(std::uintptr_t rva, F ours) {
    if (at) return true;
    auto* slot = reinterpret_cast<std::atomic<F>*>(reinterpret_cast<std::uint8_t*>(GetModuleHandleW(nullptr)) + rva);
    original = slot->load();
    MEMORY_BASIC_INFORMATION m{};
    if (!original || !VirtualQuery(reinterpret_cast<void*>(original), &m, sizeof m) || !(m.Protect & 0xF0)) return false;  // not filled in yet
    slot->store(ours);
    at = slot;
    return true;
  }
  void Restore() {
    if (at) at->store(original);
    at = nullptr;
  }
};

inline PFN_vkVoidFunction LoadVulkan(const char* name, void* = nullptr) {
  return reinterpret_cast<PFN_vkVoidFunction>(GetProcAddress(GetModuleHandleW(L"vulkan-1.dll"), name));
}
#define DOLLY_VK(X)                                                                                                                           \
  X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties) X(vkGetSwapchainImagesKHR) X(vkCreateRenderPass)         \
  X(vkDestroyRenderPass) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateCommandPool)     \
  X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCreateFence)  \
  X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences) X(vkCreateSemaphore) X(vkDestroySemaphore) X(vkQueueSubmit) X(vkQueueWaitIdle)        \
  X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer) X(vkCreateBuffer) X(vkDestroyBuffer)        \
  X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory) X(vkCreateImage) X(vkDestroyImage) \
  X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkCmdCopyImage) X(vkCmdCopyBufferToImage) X(vkCreateSampler) X(vkDestroySampler)     \
  X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool)                         \
  X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets) X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateShaderModule)          \
  X(vkDestroyShaderModule) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets)                  \
  X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)                                                                        \
  X(vkCmdBlitImage) X(vkCmdClearDepthStencilImage) X(vkGetPhysicalDeviceFormatProperties)
struct Vk {
#define X(f) PFN_##f f = nullptr;
  DOLLY_VK(X)
#undef X
  bool Bind() {
    bool ok = true;
#define X(f) ok = ok && (f = reinterpret_cast<PFN_##f>(LoadVulkan(#f)));
    DOLLY_VK(X)
#undef X
    return ok;
  }
};
inline Vk vk;
inline bool Ok(VkResult r) { return r == VK_SUCCESS; }
}  // namespace dolly
