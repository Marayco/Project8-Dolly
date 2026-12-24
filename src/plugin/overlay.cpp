#include "plugin/overlay.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <vector>

#include "backends/imgui_impl_vulkan.h"
#include "imgui.h"
#include "ui/style.h"

namespace dolly::overlay {
namespace {
// The game keeps its Vulkan functions in a table of its own. These are its slots in the one supported build.
constexpr std::uintptr_t kSurfaceCaps = 0x22A41C0, kAcquire = 0x22A41E0, kCreateSwapchain = 0x22A41E8, kPresent = 0x22A4200;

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
Slot<PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR> g_caps;
Slot<PFN_vkAcquireNextImageKHR> g_acquire;
Slot<PFN_vkCreateSwapchainKHR> g_create;
Slot<PFN_vkQueuePresentKHR> g_present;
std::atomic<int> g_inside{0};  // threads inside one of the detours
struct Inside {
  Inside() { ++g_inside; }
  ~Inside() { --g_inside; }
};

PFN_vkVoidFunction Load(const char* name, void* = nullptr) {
  return reinterpret_cast<PFN_vkVoidFunction>(GetProcAddress(GetModuleHandleW(L"vulkan-1.dll"), name));
}
#define DOLLY_VK(X)                                                                                                                       \
  X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceMemoryProperties) X(vkGetSwapchainImagesKHR) X(vkCreateRenderPass)      \
  X(vkDestroyRenderPass) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateFramebuffer) X(vkDestroyFramebuffer) X(vkCreateCommandPool) \
  X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkResetCommandBuffer) X(vkBeginCommandBuffer) X(vkEndCommandBuffer)               \
  X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences) X(vkCreateSemaphore) X(vkDestroySemaphore) X(vkQueueSubmit)      \
  X(vkQueueWaitIdle) X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdPipelineBarrier) X(vkCmdCopyImageToBuffer) X(vkCreateBuffer)    \
  X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory) X(vkMapMemory)
struct Vk {
#define X(f) PFN_##f f = nullptr;
  DOLLY_VK(X)
#undef X
  bool Bind() {
    bool ok = true;
#define X(f) ok = ok && (f = reinterpret_cast<PFN_##f>(Load(#f)));
    DOLLY_VK(X)
#undef X
    return ok;
  }
} vk;

// ---- the presenting thread's side
struct Image {
  VkImageView view = VK_NULL_HANDLE;
  VkFramebuffer frame = VK_NULL_HANDLE;
  VkSemaphore drawn = VK_NULL_HANDLE;
};
// Submissions take turns, so a turn's fence also says that ImGui's vertex buffer from that long ago is free.
struct Turn {
  VkCommandBuffer commands = VK_NULL_HANDLE;
  VkFence fence = VK_NULL_HANDLE;
};
VkPhysicalDevice g_gpu = VK_NULL_HANDLE;
VkDevice g_device = VK_NULL_HANDLE;
VkSwapchainKHR g_chain = VK_NULL_HANDLE;
VkFormat g_format = VK_FORMAT_UNDEFINED;
VkExtent2D g_size{};
bool g_can_read = false;
VkRenderPass g_pass = VK_NULL_HANDLE;
VkCommandPool g_pool = VK_NULL_HANDLE;
std::vector<Image> g_images;
std::vector<Turn> g_turns;
std::size_t g_turn = 0;
std::atomic<bool> g_ask_again{false};  // make the game build its swapchain anew, so Dolly sees how
std::atomic<bool> g_leaving{false}, g_failed{false};
HANDLE g_gone = nullptr;

// ---- shared: the interface's context, used by both threads under this lock
std::mutex g_ui;
ImGuiContext* g_context = nullptr;
bool g_backend = false, g_show = false;
float g_scale = 0;
#ifdef DOLLY_DEV
std::string g_shot;
HANDLE g_shot_done = nullptr;
#endif

bool Ok(VkResult r) { return r == VK_SUCCESS; }

void DropImages() {
  for (Turn& t : g_turns)
    if (t.fence) vk.vkWaitForFences(g_device, 1, &t.fence, VK_TRUE, 1'000'000'000), vk.vkDestroyFence(g_device, t.fence, nullptr);
  g_turns.clear();
  for (Image& i : g_images) {
    if (i.frame) vk.vkDestroyFramebuffer(g_device, i.frame, nullptr);
    if (i.view) vk.vkDestroyImageView(g_device, i.view, nullptr);
    if (i.drawn) vk.vkDestroySemaphore(g_device, i.drawn, nullptr);
  }
  g_images.clear();
  if (g_pool) vk.vkDestroyCommandPool(g_device, g_pool, nullptr);
  g_pool = VK_NULL_HANDLE;
}

// The queue family the game picks for drawing: graphics, compute and transfer with the fewest other abilities, then the most queues.
std::uint32_t DrawingFamily() {
  std::uint32_t n = 0;
  vk.vkGetPhysicalDeviceQueueFamilyProperties(g_gpu, &n, nullptr);
  std::vector<VkQueueFamilyProperties> families(n);
  vk.vkGetPhysicalDeviceQueueFamilyProperties(g_gpu, &n, families.data());
  constexpr VkQueueFlags kNeed = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
  std::uint32_t best = 0, queues = 0;
  int bits = 33;
  for (std::uint32_t i = 0; i < n; ++i) {
    if ((families[i].queueFlags & kNeed) != kNeed) continue;
    const int b = std::popcount(families[i].queueFlags);
    if (b < bits || (b == bits && families[i].queueCount > queues)) best = i, bits = b, queues = families[i].queueCount;
  }
  return best;
}

bool MakePass() {
  VkAttachmentDescription a{};
  a.format = g_format;
  a.samples = VK_SAMPLE_COUNT_1_BIT;
  a.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
  a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  a.initialLayout = a.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub{};
  sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  sub.colorAttachmentCount = 1;
  sub.pColorAttachments = &ref;
  constexpr VkPipelineStageFlags kDraw = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr VkAccessFlags kAccess = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  const VkSubpassDependency order[2] = {{VK_SUBPASS_EXTERNAL, 0, kDraw, kDraw, 0, kAccess, 0},
                                        {0, VK_SUBPASS_EXTERNAL, kDraw, VK_PIPELINE_STAGE_TRANSFER_BIT, kAccess, VK_ACCESS_TRANSFER_READ_BIT, 0}};
  VkRenderPassCreateInfo c{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  c.attachmentCount = 1;
  c.pAttachments = &a;
  c.subpassCount = 1;
  c.pSubpasses = &sub;
  c.dependencyCount = 2;
  c.pDependencies = order;
  return Ok(vk.vkCreateRenderPass(g_device, &c, nullptr, &g_pass));
}

bool MakeImages(std::uint32_t family) {
  std::uint32_t n = 0;
  if (!Ok(vk.vkGetSwapchainImagesKHR(g_device, g_chain, &n, nullptr)) || !n) return false;
  std::vector<VkImage> images(n);
  if (!Ok(vk.vkGetSwapchainImagesKHR(g_device, g_chain, &n, images.data()))) return false;
  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, family};
  if (!Ok(vk.vkCreateCommandPool(g_device, &pool, nullptr, &g_pool))) return false;
  for (VkImage image : images) {
    Image& i = g_images.emplace_back();
    VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    view.image = image;
    view.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view.format = g_format;
    view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (!Ok(vk.vkCreateImageView(g_device, &view, nullptr, &i.view))) return false;
    VkFramebufferCreateInfo frame{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    frame.renderPass = g_pass;
    frame.attachmentCount = 1;
    frame.pAttachments = &i.view;
    frame.width = g_size.width;
    frame.height = g_size.height;
    frame.layers = 1;
    const VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    Turn& t = g_turns.emplace_back();
    const VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, nullptr, VK_FENCE_CREATE_SIGNALED_BIT};
    const VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, g_pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
    if (!Ok(vk.vkCreateFramebuffer(g_device, &frame, nullptr, &i.frame)) || !Ok(vk.vkCreateSemaphore(g_device, &semaphore, nullptr, &i.drawn)) ||
        !Ok(vk.vkCreateFence(g_device, &fence, nullptr, &t.fence)) || !Ok(vk.vkAllocateCommandBuffers(g_device, &commands, &t.commands)))
      return false;
  }
  return true;
}

// Everything Dolly needs for the current swapchain. Needs the interface lock.
bool Prepare(VkQueue queue) {
  if (!g_images.empty()) return true;
  if (!g_gpu || !g_device || !g_chain || !g_size.width) return false;
  const std::uint32_t family = DrawingFamily();
  if ((!g_pass && !MakePass()) || !MakeImages(family)) {
    g_failed = true;  // out of memory or a lost device; what was made is freed when Dolly leaves
    return false;
  }
  if (g_backend) return true;
  ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_2, Load);
  ImGui_ImplVulkan_InitInfo info{};
  info.ApiVersion = VK_API_VERSION_1_2;  // what the game asked for
  info.Instance = reinterpret_cast<VkInstance>(1);  // only checked for being there: the backend never uses it for one window
  info.PhysicalDevice = g_gpu;
  info.Device = g_device;
  info.QueueFamily = family;
  info.Queue = queue;
  info.DescriptorPoolSize = 64;
  info.MinImageCount = 2;
  // Also how long the backend waits before it reuses a vertex buffer or frees a texture, so it must exceed what can be in flight.
  info.ImageCount = std::max<std::uint32_t>(8, static_cast<std::uint32_t>(g_images.size()) + 2);
  info.PipelineInfoMain.RenderPass = g_pass;
  g_backend = ImGui_ImplVulkan_Init(&info);
  return g_backend;
}

#ifdef DOLLY_DEV
// Copies the finished picture to a file. Called with the interface lock, inside the present, so waiting is fine.
void Copy(VkCommandBuffer commands, VkImage image, VkBuffer& buffer, VkDeviceMemory& memory) {
  const VkDeviceSize bytes = VkDeviceSize{4} * g_size.width * g_size.height;
  VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  b.size = bytes;
  b.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if (!Ok(vk.vkCreateBuffer(g_device, &b, nullptr, &buffer))) return;
  VkMemoryRequirements need;
  vk.vkGetBufferMemoryRequirements(g_device, buffer, &need);
  VkPhysicalDeviceMemoryProperties has;
  vk.vkGetPhysicalDeviceMemoryProperties(g_gpu, &has);
  VkMemoryAllocateInfo m{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, need.size, 0};
  constexpr VkMemoryPropertyFlags kHost = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  while (m.memoryTypeIndex < has.memoryTypeCount && !((need.memoryTypeBits >> m.memoryTypeIndex & 1) && (has.memoryTypes[m.memoryTypeIndex].propertyFlags & kHost) == kHost)) ++m.memoryTypeIndex;
  if (!Ok(vk.vkAllocateMemory(g_device, &m, nullptr, &memory)) || !Ok(vk.vkBindBufferMemory(g_device, buffer, memory, 0))) return;
  VkImageMemoryBarrier turn{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  turn.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  turn.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  turn.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  turn.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
  turn.srcQueueFamilyIndex = turn.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  turn.image = image;
  turn.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &turn);
  VkBufferImageCopy copy{};
  copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.imageExtent = {g_size.width, g_size.height, 1};
  vk.vkCmdCopyImageToBuffer(commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &copy);
  std::swap(turn.oldLayout, turn.newLayout);
  turn.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  turn.dstAccessMask = 0;
  vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &turn);
}
void WriteShot(VkFence fence, VkBuffer buffer, VkDeviceMemory memory) {
  void* pixels = nullptr;
  if (memory && Ok(vk.vkWaitForFences(g_device, 1, &fence, VK_TRUE, 2'000'000'000)) && Ok(vk.vkMapMemory(g_device, memory, 0, VK_WHOLE_SIZE, 0, &pixels))) {
    const DWORD bytes = 4 * g_size.width * g_size.height;
    BITMAPFILEHEADER file{0x4D42, 54 + bytes, 0, 0, 54};
    BITMAPINFOHEADER info{40, static_cast<LONG>(g_size.width), -static_cast<LONG>(g_size.height), 1, 32, BI_RGB, bytes, 0, 0, 0, 0};
    if (std::FILE* f = _fsopen(g_shot.c_str(), "wb", _SH_DENYRW)) {
      std::fwrite(&file, sizeof file, 1, f);
      std::fwrite(&info, sizeof info, 1, f);
      std::fwrite(pixels, 1, bytes, f);
      std::fclose(f);
    }
  }
  if (buffer) vk.vkDestroyBuffer(g_device, buffer, nullptr);
  if (memory) vk.vkFreeMemory(g_device, memory, nullptr);
  g_shot.clear();
  SetEvent(g_shot_done);
}
#endif

// Draws the interface over image index, after the game's own work on it. True when signal is what the present has to wait for now.
bool Draw(VkQueue queue, const VkPresentInfoKHR& info, std::uint32_t index, VkSemaphore& signal) {
  std::lock_guard lock(g_ui);
  // Built for this very picture size, or not at all: the window may have changed since.
  ImDrawData* data = g_show ? ImGui::GetDrawData() : nullptr;
  if (data && (data->DisplaySize.x != g_size.width || data->DisplaySize.y != g_size.height)) data = nullptr;
  bool wanted = data != nullptr;
#ifdef DOLLY_DEV
  const bool shot = !g_shot.empty() && g_can_read;
  wanted = wanted || shot;
#endif
  if (g_failed || !Prepare(queue) || !wanted || index >= g_images.size()) return false;
  const Image& i = g_images[index];
  const Turn& t = g_turns[g_turn++ % g_turns.size()];
  if (!Ok(vk.vkWaitForFences(g_device, 1, &t.fence, VK_TRUE, 1'000'000'000))) return false;
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
  if (!Ok(vk.vkResetCommandBuffer(t.commands, 0)) || !Ok(vk.vkBeginCommandBuffer(t.commands, &begin))) return false;
  VkRenderPassBeginInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  pass.renderPass = g_pass;
  pass.framebuffer = i.frame;
  pass.renderArea.extent = g_size;
  vk.vkCmdBeginRenderPass(t.commands, &pass, VK_SUBPASS_CONTENTS_INLINE);
  if (data) ImGui_ImplVulkan_RenderDrawData(data, t.commands);
  vk.vkCmdEndRenderPass(t.commands);
#ifdef DOLLY_DEV
  VkBuffer buffer = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  if (shot) {
    std::uint32_t n = static_cast<std::uint32_t>(g_images.size());
    std::vector<VkImage> images(n);
    vk.vkGetSwapchainImagesKHR(g_device, g_chain, &n, images.data());
    Copy(t.commands, images[index], buffer, memory);
  }
#endif
  if (!Ok(vk.vkEndCommandBuffer(t.commands))) return false;
  const std::vector<VkPipelineStageFlags> stages(info.waitSemaphoreCount, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  submit.waitSemaphoreCount = info.waitSemaphoreCount;
  submit.pWaitSemaphores = info.pWaitSemaphores;
  submit.pWaitDstStageMask = stages.data();
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &t.commands;
  submit.signalSemaphoreCount = 1;
  submit.pSignalSemaphores = &i.drawn;
  vk.vkResetFences(g_device, 1, &t.fence);
  if (!Ok(vk.vkQueueSubmit(queue, 1, &submit, t.fence))) {
    g_failed = true;
    return false;
  }
#ifdef DOLLY_DEV
  if (shot) WriteShot(t.fence, buffer, memory);
#endif
  signal = i.drawn;
  return true;
}

// Frees everything: on the presenting thread, which may touch the queue, or without a queue once nothing presents any more.
void Leave(VkQueue queue) {
  std::lock_guard lock(g_ui);
  if (queue) vk.vkQueueWaitIdle(queue);
  for (const Turn& t : g_turns)
    if (t.fence) vk.vkWaitForFences(g_device, 1, &t.fence, VK_TRUE, 1'000'000'000);
  if (g_backend) ImGui_ImplVulkan_Shutdown();
  g_backend = g_show = false;
  DropImages();
  if (g_pass) vk.vkDestroyRenderPass(g_device, g_pass, nullptr);
  g_pass = VK_NULL_HANDLE;
  SetEvent(g_gone);
}

// ---- the detours. The game holds its own queue lock around a present, so Dolly may submit there.
VkResult VKAPI_CALL OnSurfaceCaps(VkPhysicalDevice gpu, VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR* caps) {
  Inside inside;
  const VkResult r = g_caps.original(gpu, surface, caps);
  g_gpu = gpu;
  g_can_read = Ok(r) && (caps->supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  return r;
}

VkResult VKAPI_CALL OnAcquire(VkDevice device, VkSwapchainKHR chain, std::uint64_t timeout, VkSemaphore semaphore, VkFence fence, std::uint32_t* index) {
  Inside inside;
  if (g_ask_again.exchange(false)) return VK_ERROR_OUT_OF_DATE_KHR;
  return g_acquire.original(device, chain, timeout, semaphore, fence, index);
}

VkResult VKAPI_CALL OnCreateSwapchain(VkDevice device, const VkSwapchainCreateInfoKHR* info, const VkAllocationCallbacks* allocator, VkSwapchainKHR* chain) {
  Inside inside;
  std::lock_guard lock(g_ui);
  if (g_device) DropImages();  // the game has already waited for its queue
  VkSwapchainCreateInfoKHR c = *info;
#ifdef DOLLY_DEV
  if (g_can_read) c.imageUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
#endif
  const VkResult r = g_create.original(device, &c, allocator, chain);
  g_chain = Ok(r) ? *chain : VK_NULL_HANDLE;
  g_device = device;
  if (g_format != VK_FORMAT_UNDEFINED && g_format != c.imageFormat) g_failed = true;  // never seen: the interface was built for the old format
  g_format = c.imageFormat;
  g_size = c.imageExtent;
  return r;
}

VkResult VKAPI_CALL OnPresent(VkQueue queue, const VkPresentInfoKHR* info) {
  Inside inside;
  if (g_leaving) {
    if (WaitForSingleObject(g_gone, 0) != WAIT_OBJECT_0) Leave(queue);
    return g_present.original(queue, info);
  }
  VkSemaphore drawn = VK_NULL_HANDLE;
  if (info->swapchainCount != 1 || info->pSwapchains[0] != g_chain || !Draw(queue, *info, info->pImageIndices[0], drawn)) return g_present.original(queue, info);
  VkPresentInfoKHR p = *info;
  p.waitSemaphoreCount = 1;
  p.pWaitSemaphores = &drawn;
  return g_present.original(queue, &p);
}

ImGuiKey ToKey(std::uint32_t code) {
  if (code >= '0' && code <= '9') return static_cast<ImGuiKey>(ImGuiKey_0 + (code - '0'));
  if (code >= 'A' && code <= 'Z') return static_cast<ImGuiKey>(ImGuiKey_A + (code - 'A'));
  if (code >= VK_NUMPAD0 && code <= VK_NUMPAD9) return static_cast<ImGuiKey>(ImGuiKey_Keypad0 + (code - VK_NUMPAD0));
  switch (code) {
    case VK_TAB: return ImGuiKey_Tab;
    case VK_LEFT: return ImGuiKey_LeftArrow;
    case VK_RIGHT: return ImGuiKey_RightArrow;
    case VK_UP: return ImGuiKey_UpArrow;
    case VK_DOWN: return ImGuiKey_DownArrow;
    case VK_HOME: return ImGuiKey_Home;
    case VK_END: return ImGuiKey_End;
    case VK_DELETE: return ImGuiKey_Delete;
    case VK_BACK: return ImGuiKey_Backspace;
    case VK_SPACE: return ImGuiKey_Space;
    case VK_RETURN: return ImGuiKey_Enter;
    case VK_ESCAPE: return ImGuiKey_Escape;
    case VK_DECIMAL: return ImGuiKey_KeypadDecimal;
    case VK_SUBTRACT: return ImGuiKey_KeypadSubtract;
    case VK_CONTROL: return ImGuiKey_LeftCtrl;
    case VK_SHIFT: return ImGuiKey_LeftShift;
    case VK_MENU: return ImGuiKey_LeftAlt;
  }
  return ImGuiKey_None;
}
}  // namespace

bool Install(std::string& problem) {
  if (!GetModuleHandleW(L"vulkan-1.dll") || !vk.Bind()) {
    problem = "The game is not drawing with Vulkan.";
    return false;
  }
  if (!g_gone) g_gone = CreateEventW(nullptr, TRUE, FALSE, nullptr);
#ifdef DOLLY_DEV
  if (!g_shot_done) g_shot_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
#endif
  if (!g_context) {
    IMGUI_CHECKVERSION();
    g_context = ImGui::CreateContext();
    ImGui::GetIO().IniFilename = ImGui::GetIO().LogFilename = nullptr;
    ui::LoadFonts();
  }
  if (!g_caps.Set(kSurfaceCaps, OnSurfaceCaps) || !g_create.Set(kCreateSwapchain, OnCreateSwapchain) || !g_present.Set(kPresent, OnPresent) ||
      !g_acquire.Set(kAcquire, OnAcquire)) {
    problem = "The game's drawing functions are not where they should be.";
    return false;
  }
  g_ask_again = true;
  return true;
}

bool Remove() {
  g_leaving = true;
  const bool gone = !g_device || WaitForSingleObject(g_gone, 3000) == WAIT_OBJECT_0;
  g_caps.Restore();
  g_acquire.Restore();
  g_create.Restore();
  g_present.Restore();
  for (int i = 0; i < 300 && g_inside; ++i) Sleep(10);
  if (g_inside) return false;
  if (!gone) Leave(VK_NULL_HANDLE);  // minimised: nothing was presented
  std::lock_guard lock(g_ui);
  if (g_context) ImGui::DestroyContext(g_context);
  g_context = nullptr;
  return true;
}

Focus Frame(const window::Input& input, float seconds, bool show, const std::function<void(float)>& build) {
  std::lock_guard lock(g_ui);
  if (!g_backend) return {};
  const bool visible = input.width > 0 && input.height > 0;
  ImGuiIO& io = ImGui::GetIO();
  const float sx = visible ? g_size.width / input.width : 1, sy = visible ? g_size.height / input.height : 1;
  for (const window::Event& e : input.events) {
    switch (e.type) {
      case window::Event::kKey:
        if (const ImGuiKey key = ToKey(e.code); key != ImGuiKey_None) io.AddKeyEvent(key, e.down);
        if (e.code == VK_CONTROL) io.AddKeyEvent(ImGuiMod_Ctrl, e.down);
        if (e.code == VK_SHIFT) io.AddKeyEvent(ImGuiMod_Shift, e.down);
        break;
      case window::Event::kChar: io.AddInputCharacterUTF16(static_cast<ImWchar16>(e.code)); break;
      case window::Event::kMouse: if (visible) io.AddMousePosEvent(e.x * sx, e.y * sy); break;
      case window::Event::kButton: io.AddMouseButtonEvent(static_cast<int>(e.code), e.down); break;
      case window::Event::kWheel: io.AddMouseWheelEvent(0, e.y); break;
      case window::Event::kAway: io.AddMousePosEvent(-FLT_MAX, -FLT_MAX); break;
      case window::Event::kBlur: io.ClearEventsQueue(); io.ClearInputKeys(); io.ClearInputMouse(); break;
    }
  }
  g_show = show;
  if (!show) {
    io.ClearInputKeys();
    io.ClearInputMouse();
    io.ClearEventsQueue();
    return {};
  }
  if (!visible) return {};
  io.DisplaySize = {static_cast<float>(g_size.width), static_cast<float>(g_size.height)};
  io.DeltaTime = std::clamp(seconds, 0.0001f, 0.1f);
  const float scale = std::max(0.7f, std::round(g_size.height / 1080.f * 8) / 8);
  if (scale != g_scale) ui::ApplyStyle(g_scale = scale);
  ImGui_ImplVulkan_NewFrame();
  ImGui::NewFrame();
  build(scale);
  ImGui::Render();
  window::SetPointer(ImGui::GetMouseCursor());
  return {io.WantCaptureMouse, io.WantTextInput};
}

#ifdef DOLLY_DEV
bool Shot(const std::string& file) {
  {
    std::lock_guard lock(g_ui);
    g_shot = file;
  }
  return WaitForSingleObject(g_shot_done, 3000) == WAIT_OBJECT_0;
}
#endif
}  // namespace dolly::overlay
