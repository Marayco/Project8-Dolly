#include "plugin/shadows.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "core/shadow_shader.h"
#include "plugin/vulkan.h"

namespace dolly::shadows {
namespace {
constexpr VkImageLayout kRead = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kDest = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, kSource = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                        kPaint = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

// ---- what the game has made. All of it under one lock.
struct View {
  VkImage image;
  VkImageViewCreateInfo info;
  bool depth;
};
struct Frame {
  VkImage depth;
  std::uint32_t side;
};
// A place in a descriptor set where the game put a depth picture to be read.
struct Place {
  std::uint32_t binding, element;
  VkDescriptorType type;
  VkDescriptorImageInfo own;
  VkImage image;
  bool ours;
};
struct Large {
  int times = 1;
  VkImage depth = VK_NULL_HANDLE, colour = VK_NULL_HANDLE;
  VkDeviceMemory memory[2] = {};
  VkImageView depth_view = VK_NULL_HANDLE, colour_view = VK_NULL_HANDLE;
  VkFramebuffer frame = VK_NULL_HANDLE;
  std::vector<std::pair<VkImageViewCreateInfo, VkImageView>> read;
  VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
  bool cleared = false, missed = false, ready = false;
};
struct Shadow {
  std::uint32_t side = 0;
  VkFormat depth = VK_FORMAT_UNDEFINED, colour = VK_FORMAT_UNDEFINED;
  std::uint64_t painted = 0;  // the last picture it was painted for
  Large* large = nullptr;
};
std::mutex g_lock;
std::unordered_map<VkImageView, View> g_views;
std::unordered_map<VkFramebuffer, Frame> g_frames;
std::unordered_map<VkImage, Shadow> g_shadows;
std::unordered_map<VkDescriptorSet, std::vector<Place>> g_places;
std::unordered_map<VkDescriptorSet, VkDescriptorPool> g_pool_of;
std::unordered_map<VkDescriptorPool, std::vector<VkDescriptorSet>> g_sets_of;
struct Old {
  Large* large;
  std::uint64_t until;
};
std::vector<Old> g_old;

std::atomic<int> g_want{1}, g_larges{0};
std::atomic<bool> g_stopping{false}, g_stopped{false};
int g_failed = 0;  // the size there was no room for
std::uint64_t g_shown = 0, g_unknown = 0, g_waiting = 0;  // the last: pictures with shadows that should be larger and are not
VkPhysicalDevice g_gpu = VK_NULL_HANDLE;
VkDevice g_device = VK_NULL_HANDLE;

Slot<PFN_vkCreateImageView> g_create_view;
Slot<PFN_vkDestroyImageView> g_destroy_view;
Slot<PFN_vkCreateFramebuffer> g_create_frame;
Slot<PFN_vkDestroyFramebuffer> g_destroy_frame;
Slot<PFN_vkAllocateDescriptorSets> g_allocate;
Slot<PFN_vkFreeDescriptorSets> g_free;
Slot<PFN_vkResetDescriptorPool> g_reset;
Slot<PFN_vkDestroyDescriptorPool> g_destroy_pool;
Slot<PFN_vkUpdateDescriptorSets> g_update;
Slot<PFN_vkCreateShaderModule> g_shader;
Slot<PFN_vkCmdSetViewport> g_viewport;
Slot<PFN_vkCmdSetScissor> g_scissor;
Slot<PFN_vkCmdEndRenderPass> g_end;
Slot<PFN_vkCmdClearDepthStencilImage> g_clear;
Slot<PFN_vkCmdClearAttachments> g_clear_part;

// ---- the thread that records the pass
struct Recording {
  VkCommandBuffer commands = VK_NULL_HANDLE;
  VkViewport viewport{};
  VkRect2D scissor{};
  bool has_viewport = false, has_scissor = false;
  float times = 0;  // while in a larger pass
};
thread_local Recording t_now;
Recording& Now(VkCommandBuffer commands) {
  if (t_now.commands != commands) t_now = {commands};
  return t_now;
}
VkViewport Times(VkViewport v, float k) { return v.x *= k, v.y *= k, v.width *= k, v.height *= k, v; }
VkRect2D Times(VkRect2D r, float k) {
  const auto n = static_cast<std::uint32_t>(k);
  const auto side = [n](std::uint32_t v) { return v > 0x7FFFFFFF / n ? 0x7FFFFFFFu : v * n; };
  return {{r.offset.x * static_cast<int>(n), r.offset.y * static_cast<int>(n)}, {side(r.extent.width), side(r.extent.height)}};
}

// ---- making and freeing
bool MakeImage(VkFormat format, std::uint32_t side, VkImageUsageFlags usage, VkImageAspectFlags aspect, VkImage& image, VkDeviceMemory& memory, VkImageView& view) {
  VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  c.imageType = VK_IMAGE_TYPE_2D;
  c.format = format;
  c.extent = {side, side, 1};
  c.mipLevels = c.arrayLayers = 1;
  c.samples = VK_SAMPLE_COUNT_1_BIT;
  c.usage = usage;
  if (!Ok(vk.vkCreateImage(g_device, &c, nullptr, &image))) return false;
  VkMemoryRequirements need;
  vk.vkGetImageMemoryRequirements(g_device, image, &need);
  VkPhysicalDeviceMemoryProperties has;
  vk.vkGetPhysicalDeviceMemoryProperties(g_gpu, &has);
  VkMemoryAllocateInfo a{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, need.size, VK_MAX_MEMORY_TYPES};
  for (std::uint32_t i = 0; i < has.memoryTypeCount && a.memoryTypeIndex == VK_MAX_MEMORY_TYPES; ++i)
    if ((need.memoryTypeBits >> i & 1) && (has.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) a.memoryTypeIndex = i;
  if (a.memoryTypeIndex == VK_MAX_MEMORY_TYPES || !Ok(vk.vkAllocateMemory(g_device, &a, nullptr, &memory)) || !Ok(vk.vkBindImageMemory(g_device, image, memory, 0))) return false;
  VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  v.image = image;
  v.viewType = VK_IMAGE_VIEW_TYPE_2D;
  v.format = format;
  v.subresourceRange = {aspect, 0, 1, 0, 1};
  return Ok(vk.vkCreateImageView(g_device, &v, nullptr, &view));
}
VkImageAspectFlags Aspects(VkFormat f) {
  return f == VK_FORMAT_D32_SFLOAT || f == VK_FORMAT_D16_UNORM ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
}
void Free(Large* l) {
  if (l->frame) vk.vkDestroyFramebuffer(g_device, l->frame, nullptr);
  for (auto& [info, view] : l->read) vk.vkDestroyImageView(g_device, view, nullptr);
  for (VkImageView v : {l->depth_view, l->colour_view})
    if (v) vk.vkDestroyImageView(g_device, v, nullptr);
  for (VkImage i : {l->depth, l->colour})
    if (i) vk.vkDestroyImage(g_device, i, nullptr);
  for (VkDeviceMemory m : l->memory)
    if (m) vk.vkFreeMemory(g_device, m, nullptr);
  delete l;
}
Large* Make(const Shadow& s, int times) {
  VkFormatProperties can{};
  vk.vkGetPhysicalDeviceFormatProperties(g_gpu, s.depth, &can);
  constexpr VkFormatFeatureFlags kNeeds = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT;
  if ((can.optimalTilingFeatures & kNeeds) != kNeeds) return nullptr;
  auto* l = new Large;
  l->times = times;
  const std::uint32_t side = s.side * times;
  constexpr VkImageUsageFlags kBoth = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  if (MakeImage(s.depth, side, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | kBoth, Aspects(s.depth), l->depth, l->memory[0], l->depth_view) &&
      (s.colour == VK_FORMAT_UNDEFINED || MakeImage(s.colour, side, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, l->colour, l->memory[1], l->colour_view)))
    return l;
  Free(l);
  return nullptr;
}
bool Same(const VkImageViewCreateInfo& a, const VkImageViewCreateInfo& b) {
  const VkComponentMapping &c = a.components, &d = b.components;
  return a.viewType == b.viewType && a.format == b.format && a.subresourceRange.aspectMask == b.subresourceRange.aspectMask && c.r == d.r && c.g == d.g && c.b == d.b && c.a == d.a;
}
// The larger picture, seen the way the game looks at its own.
VkImageView Read(Large& l, const VkImageViewCreateInfo& own) {
  for (auto& [info, view] : l.read)
    if (Same(info, own)) return view;
  VkImageViewCreateInfo c = own;
  c.pNext = nullptr;
  c.image = l.depth;
  VkImageView view = VK_NULL_HANDLE;
  if (!Ok(vk.vkCreateImageView(g_device, &c, nullptr, &view))) return VK_NULL_HANDLE;
  l.read.emplace_back(own, view);
  return view;
}

// ---- the places. Nothing the graphics card is still working on may use them.
void Point(VkDescriptorSet set, const Place& p, VkImageView view) {
  VkDescriptorImageInfo i = p.own;
  if (view) i.imageView = view;
  const VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, p.binding, p.element, 1, p.type, &i, nullptr, nullptr};
  vk.vkUpdateDescriptorSets(g_device, 1, &w, 0, nullptr);
}
VkImageView Larger(const Place& p) {
  const auto s = g_shadows.find(p.image);
  const auto v = g_views.find(p.own.imageView);
  return s != g_shadows.end() && s->second.large && s->second.large->ready && v != g_views.end() ? Read(*s->second.large, v->second.info) : VK_NULL_HANDLE;
}
void PutBack(VkImage image) {
  for (auto& [set, places] : g_places)
    for (Place& p : places)
      if (p.ours && p.image == image) Point(set, p, VK_NULL_HANDLE), p.ours = false;
}
void Retire(Shadow& s) {
  if (!s.large) return;
  g_old.push_back({std::exchange(s.large, nullptr), g_shown + 30});
  --g_larges;
}
void Forget(VkDescriptorSet set) {
  g_places.erase(set);
  g_pool_of.erase(set);
}
void Empty(VkDescriptorPool pool) {
  if (const auto sets = g_sets_of.find(pool); sets != g_sets_of.end()) {
    for (VkDescriptorSet s : sets->second)
      if (const auto of = g_pool_of.find(s); of != g_pool_of.end() && of->second == pool) Forget(s);
    sets->second.clear();
  }
}

// ---- the detours
VkResult VKAPI_CALL OnCreateView(VkDevice device, const VkImageViewCreateInfo* info, const VkAllocationCallbacks* allocator, VkImageView* view) {
  Inside inside;
  const VkResult r = g_create_view.original(device, info, allocator, view);
  if (Ok(r)) {
    std::lock_guard lock(g_lock);
    g_views[*view] = {info->image, *info, (info->subresourceRange.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) != 0};
  }
  return r;
}
void VKAPI_CALL OnDestroyView(VkDevice device, VkImageView view, const VkAllocationCallbacks* allocator) {
  Inside inside;
  {
    std::lock_guard lock(g_lock);
    if (const auto v = g_views.find(view); v != g_views.end()) {
      if (v->second.depth)
        for (auto& [set, places] : g_places) std::erase_if(places, [view](const Place& p) { return p.own.imageView == view; });
      g_views.erase(v);
    }
  }
  g_destroy_view.original(device, view, allocator);
}
VkResult VKAPI_CALL OnCreateFrame(VkDevice device, const VkFramebufferCreateInfo* info, const VkAllocationCallbacks* allocator, VkFramebuffer* frame) {
  Inside inside;
  const VkResult r = g_create_frame.original(device, info, allocator, frame);
  if (!Ok(r) || (info->flags & VK_FRAMEBUFFER_CREATE_IMAGELESS_BIT)) return r;
  std::lock_guard lock(g_lock);
  const View *depth = nullptr, *colour = nullptr;
  for (std::uint32_t i = 0; i < info->attachmentCount; ++i)
    if (const auto v = g_views.find(info->pAttachments[i]); v != g_views.end()) (v->second.depth ? depth : colour) = &v->second;
  if (!depth) {
    if (info->width == info->height && (info->width == 1024 || info->width == 512) && info->attachmentCount == 2) g_unknown = g_shown;
    return r;
  }
  const auto known = g_shadows.find(depth->image);
  const bool square = info->width == info->height && (info->width == 1024 || info->width == 512) && info->layers == 1 && info->attachmentCount == 1u + (colour != nullptr);
  // The same handle, but another picture by now.
  if (known != g_shadows.end() && (!square || known->second.side != info->width || known->second.depth != depth->info.format || known->second.colour != (colour ? colour->info.format : VK_FORMAT_UNDEFINED))) {
    PutBack(depth->image);
    Retire(known->second);
    g_shadows.erase(known);
  }
  if (!square) return r;
  Shadow& s = g_shadows[depth->image];
  s.side = info->width, s.depth = depth->info.format, s.colour = colour ? colour->info.format : VK_FORMAT_UNDEFINED;
  g_frames[*frame] = {depth->image, info->width};
  return r;
}
void VKAPI_CALL OnDestroyFrame(VkDevice device, VkFramebuffer frame, const VkAllocationCallbacks* allocator) {
  Inside inside;
  {
    std::lock_guard lock(g_lock);
    g_frames.erase(frame);
  }
  g_destroy_frame.original(device, frame, allocator);
}
VkResult VKAPI_CALL OnAllocate(VkDevice device, const VkDescriptorSetAllocateInfo* info, VkDescriptorSet* sets) {
  Inside inside;
  const VkResult r = g_allocate.original(device, info, sets);
  if (!Ok(r)) return r;
  std::lock_guard lock(g_lock);
  auto& all = g_sets_of[info->descriptorPool];
  for (std::uint32_t i = 0; i < info->descriptorSetCount; ++i) {
    g_places.erase(sets[i]);
    g_pool_of[sets[i]] = info->descriptorPool;
    all.push_back(sets[i]);
  }
  return r;
}
VkResult VKAPI_CALL OnFree(VkDevice device, VkDescriptorPool pool, std::uint32_t count, const VkDescriptorSet* sets) {
  Inside inside;
  {
    std::lock_guard lock(g_lock);
    for (std::uint32_t i = 0; i < count; ++i) {
      if (!sets[i]) continue;
      Forget(sets[i]);
      if (const auto all = g_sets_of.find(pool); all != g_sets_of.end()) std::erase(all->second, sets[i]);
    }
  }
  return g_free.original(device, pool, count, sets);
}
VkResult VKAPI_CALL OnReset(VkDevice device, VkDescriptorPool pool, VkDescriptorPoolResetFlags flags) {
  Inside inside;
  {
    std::lock_guard lock(g_lock);
    Empty(pool);
  }
  return g_reset.original(device, pool, flags);
}
void VKAPI_CALL OnDestroyPool(VkDevice device, VkDescriptorPool pool, const VkAllocationCallbacks* allocator) {
  Inside inside;
  {
    std::lock_guard lock(g_lock);
    Empty(pool);
    g_sets_of.erase(pool);
  }
  g_destroy_pool.original(device, pool, allocator);
}
void VKAPI_CALL OnUpdate(VkDevice device, std::uint32_t count, const VkWriteDescriptorSet* writes, std::uint32_t copies, const VkCopyDescriptorSet* copy) {
  Inside inside;
  // Most of these are of no interest, and there are many.
  std::vector<VkWriteDescriptorSet> changed;
  std::vector<std::vector<VkDescriptorImageInfo>> infos;
  std::lock_guard lock(g_lock);
  for (std::uint32_t i = 0; i < count; ++i) {
    const VkWriteDescriptorSet& w = writes[i];
    const auto had = g_places.find(w.dstSet);
    if (had != g_places.end())
      std::erase_if(had->second, [&w](const Place& p) { return p.binding == w.dstBinding && p.element >= w.dstArrayElement && p.element < w.dstArrayElement + w.descriptorCount; });
    if ((w.descriptorType != VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER && w.descriptorType != VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE) || !w.pImageInfo || !g_pool_of.contains(w.dstSet)) continue;
    for (std::uint32_t j = 0; j < w.descriptorCount; ++j) {
      const auto v = g_views.find(w.pImageInfo[j].imageView);
      if (v == g_views.end() || !v->second.depth) continue;
      Place p{w.dstBinding, w.dstArrayElement + j, w.descriptorType, w.pImageInfo[j], v->second.image, false};
      if (const VkImageView larger = Larger(p)) {
        if (changed.empty()) changed.assign(writes, writes + count), infos.resize(count);
        if (infos[i].empty()) infos[i].assign(w.pImageInfo, w.pImageInfo + w.descriptorCount), changed[i].pImageInfo = infos[i].data();
        infos[i][j].imageView = larger;
        p.ours = true;
      }
      g_places[w.dstSet].push_back(p);
    }
  }
  g_update.original(device, count, changed.empty() ? writes : changed.data(), copies, copy);
}

// Whatever size the pictures have, the shaders that read them have to know it. At the game's own size nothing changes.
std::atomic<int> g_modules{0}, g_measured{0};
VkResult VKAPI_CALL OnCreateShader(VkDevice device, const VkShaderModuleCreateInfo* info, const VkAllocationCallbacks* allocator, VkShaderModule* shader) {
  Inside inside;
  ++g_modules;
  const auto measured = MeasureShadows(info->pCode, info->codeSize / 4);
  if (measured.empty()) return g_shader.original(device, info, allocator, shader);
  VkShaderModuleCreateInfo c = *info;
  c.pCode = measured.data();
  c.codeSize = measured.size() * 4;
  if (const VkResult r = g_shader.original(device, &c, allocator, shader); Ok(r)) return ++g_measured, r;
  return g_shader.original(device, info, allocator, shader);
}
void VKAPI_CALL OnViewport(VkCommandBuffer commands, std::uint32_t first, std::uint32_t count, const VkViewport* v) {
  Inside inside;
  Recording& now = Now(commands);
  if (first == 0 && count) now.viewport = v[0], now.has_viewport = true;
  if (now.times > 0 && first == 0 && count == 1) {
    const VkViewport larger = Times(*v, now.times);
    return g_viewport.original(commands, 0, 1, &larger);
  }
  g_viewport.original(commands, first, count, v);
}
void VKAPI_CALL OnScissor(VkCommandBuffer commands, std::uint32_t first, std::uint32_t count, const VkRect2D* r) {
  Inside inside;
  Recording& now = Now(commands);
  if (first == 0 && count) now.scissor = r[0], now.has_scissor = true;
  if (now.times > 0 && first == 0 && count == 1) {
    const VkRect2D larger = Times(*r, now.times);
    return g_scissor.original(commands, 0, 1, &larger);
  }
  g_scissor.original(commands, first, count, r);
}
void VKAPI_CALL OnClearPart(VkCommandBuffer commands, std::uint32_t count, const VkClearAttachment* what, std::uint32_t rects, const VkClearRect* where) {
  Inside inside;
  if (Recording& now = Now(commands); now.times > 0) {
    std::vector<VkClearRect> larger(where, where + rects);
    for (VkClearRect& r : larger) r.rect = Times(r.rect, now.times);
    return g_clear_part.original(commands, count, what, rects, larger.data());
  }
  g_clear_part.original(commands, count, what, rects, where);
}
void VKAPI_CALL OnEnd(VkCommandBuffer commands) {
  Inside inside;
  g_end.original(commands);
  Recording& now = Now(commands);
  if (now.times <= 0) return;
  now.times = 0;
  vk.vkCmdSetViewport(commands, 0, 1, &now.viewport);
  vk.vkCmdSetScissor(commands, 0, 1, &now.scissor);
}
void VKAPI_CALL OnClear(VkCommandBuffer commands, VkImage image, VkImageLayout layout, const VkClearDepthStencilValue* value, std::uint32_t count, const VkImageSubresourceRange* ranges) {
  Inside inside;
  g_clear.original(commands, image, layout, value, count, ranges);
  if (!g_larges) return;
  std::lock_guard lock(g_lock);
  if (const auto s = g_shadows.find(image); s != g_shadows.end() && s->second.large && s->second.large->layout == layout) {
    vk.vkCmdClearDepthStencilImage(commands, s->second.large->depth, layout, value, count, ranges);
    s->second.large->cleared = true;
    s->second.large->missed = false;
  }
}

VkImageMemoryBarrier Turn(VkImage image, VkImageAspectFlags aspects, VkImageLayout from, VkImageLayout to) {
  constexpr VkAccessFlags kAll = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
  return {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, kAll, kAll, from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, {aspects, 0, 1, 0, 1}};
}
// Both are ready to be read. The game's own is kept as it would have been, for what still looks at it.
void Copy(VkCommandBuffer commands, VkImage from, std::uint32_t from_side, VkImage to, std::uint32_t to_side, VkImageAspectFlags aspects) {
  constexpr VkPipelineStageFlags kAny = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  const VkImageMemoryBarrier before[2] = {Turn(from, aspects, kRead, kSource), Turn(to, aspects, kRead, kDest)};
  vk.vkCmdPipelineBarrier(commands, kAny, kAny, 0, 0, nullptr, 0, nullptr, 2, before);
  VkImageBlit all{};
  all.srcSubresource = all.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
  all.srcOffsets[1] = {static_cast<int>(from_side), static_cast<int>(from_side), 1};
  all.dstOffsets[1] = {static_cast<int>(to_side), static_cast<int>(to_side), 1};
  vk.vkCmdBlitImage(commands, from, kSource, to, kDest, 1, &all, VK_FILTER_NEAREST);
  const VkImageMemoryBarrier after[2] = {Turn(from, aspects, kSource, kRead), Turn(to, aspects, kDest, kRead)};
  vk.vkCmdPipelineBarrier(commands, kAny, kAny, 0, 0, nullptr, 0, nullptr, 2, after);
}
}  // namespace

void Barrier(VkCommandBuffer commands, VkPipelineStageFlags from, VkPipelineStageFlags to, std::uint32_t count, const VkImageMemoryBarrier* images) {
  if (!g_larges) return;
  std::lock_guard lock(g_lock);
  for (std::uint32_t i = 0; i < count; ++i) {
    const auto s = g_shadows.find(images[i].image);
    if (s == g_shadows.end() || !s->second.large || !(images[i].subresourceRange.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT)) continue;
    Large& l = *s->second.large;
    VkImageMemoryBarrier b = images[i];
    b.pNext = nullptr;
    b.image = l.depth;
    b.oldLayout = l.layout;
    b.subresourceRange = {Aspects(s->second.depth), 0, 1, 0, 1};
    vk.vkCmdPipelineBarrier(commands, from, to, 0, 0, nullptr, 0, nullptr, 1, &b);
    l.layout = b.newLayout;
    if (l.layout != kRead || !l.cleared) continue;
    l.cleared = false;
    const std::uint32_t side = s->second.side, large = side * l.times;
    if (l.missed) Copy(commands, images[i].image, side, l.depth, large, b.subresourceRange.aspectMask);
    else Copy(commands, l.depth, large, images[i].image, side, b.subresourceRange.aspectMask);
    l.ready = true;
  }
}

bool Begin(VkCommandBuffer commands, const VkRenderPassBeginInfo* info, VkSubpassContents contents) {
  std::lock_guard lock(g_lock);
  const auto f = g_frames.find(info->framebuffer);
  if (f == g_frames.end()) return false;
  const auto found = g_shadows.find(f->second.depth);
  if (found == g_shadows.end()) return false;
  Shadow& s = found->second;
  s.painted = g_shown;
  if (!s.large) return false;
  Large& l = *s.large;
  l.missed = true;  // until it is known to be painted
  Recording& now = Now(commands);
  if (contents != VK_SUBPASS_CONTENTS_INLINE || !l.cleared || l.layout != kPaint || info->pNext || !now.has_viewport || !now.has_scissor) return false;
  // The game makes a new pass for every picture, all of them alike, and a frame made for one fits the others.
  if (!l.frame) {
    const VkImageView views[2] = {l.colour_view ? l.colour_view : l.depth_view, l.depth_view};
    const std::uint32_t side = s.side * l.times;
    const VkFramebufferCreateInfo c{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, nullptr, 0, info->renderPass, l.colour_view ? 2u : 1u, views, side, side, 1};
    if (!Ok(vk.vkCreateFramebuffer(g_device, &c, nullptr, &l.frame))) return false;
  }
  if (l.colour) {  // nobody looks at it
    const VkImageMemoryBarrier b = Turn(l.colour, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    constexpr VkPipelineStageFlags kOut = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    vk.vkCmdPipelineBarrier(commands, kOut, kOut, 0, 0, nullptr, 0, nullptr, 1, &b);
  }
  now.times = static_cast<float>(l.times);
  VkRenderPassBeginInfo b = *info;
  b.framebuffer = l.frame;
  b.renderArea = Times(info->renderArea, now.times);
  vk.vkCmdBeginRenderPass(commands, &b, contents);
  const VkViewport viewport = Times(now.viewport, now.times);
  const VkRect2D scissor = Times(now.scissor, now.times);
  vk.vkCmdSetViewport(commands, 0, 1, &viewport);
  vk.vkCmdSetScissor(commands, 0, 1, &scissor);
  l.missed = false;
  return true;
}

void Present(VkPhysicalDevice gpu, VkDevice device, VkQueue queue) {
  if (!gpu) return;
  std::lock_guard lock(g_lock);
  ++g_shown;
  g_gpu = gpu, g_device = device;
  bool idle = false;
  const auto wait = [&] {
    if (!std::exchange(idle, true)) vk.vkQueueWaitIdle(queue);
  };
  std::erase_if(g_old, [&](Old& o) { return o.until <= g_shown ? wait(), Free(o.large), true : false; });
  const int want = g_stopping || g_want == g_failed ? 1 : g_want.load();
  bool waiting = want > 1 && g_unknown + 2 >= g_shown;
  for (auto& [image, s] : g_shadows) {
    if (s.large && s.large->times != want) {
      wait();
      PutBack(image);
      Retire(s);
    }
    if (!s.large && want > 1 && s.painted + 2 >= g_shown) {
      // Only what is read again is a shadow. A square picture the game paints for something else keeps its size.
      const bool read = std::any_of(g_places.begin(), g_places.end(), [i = image](const auto& set) { return std::any_of(set.second.begin(), set.second.end(), [i](const Place& p) { return p.image == i; }); });
      waiting |= !read;
      if (!read) continue;
      if (s.large = Make(s, want); s.large) ++g_larges;
      else g_failed = want;
    }
    if (s.large && s.large->ready)
      for (auto& [set, places] : g_places)
        for (Place& p : places)
          if (!p.ours && p.image == image)
            if (const VkImageView view = Larger(p)) wait(), Point(set, p, view), p.ours = true;
  }
  g_waiting = waiting ? g_waiting + 1 : g_larges || want == 1 ? 0 : g_waiting;
  // One the game has given up, with everything that looked at it.
  std::erase_if(g_shadows, [](auto& of) {
    const bool gone = of.second.painted + 600 < g_shown && std::none_of(g_places.begin(), g_places.end(), [&](const auto& set) { return std::any_of(set.second.begin(), set.second.end(), [&](const Place& p) { return p.image == of.first; }); });
    if (gone) Retire(of.second);
    return gone;
  });
  if (g_stopping) g_stopped = true;
}

void Drop(bool idle) {
  std::lock_guard lock(g_lock);
  // Nothing was presented since Stop.
  for (auto& [image, s] : g_shadows)
    if (s.large) PutBack(image), Retire(s);
  if (idle)
    for (Old& o : g_old) Free(o.large);
  g_old.clear();
}

void Set(int times) { g_want = times; }
int Working() {
  std::lock_guard lock(g_lock);
  return static_cast<int>(std::count_if(g_shadows.begin(), g_shadows.end(), [](const auto& s) { return s.second.large && s.second.large->ready; }));
}
bool Stuck() {
  std::lock_guard lock(g_lock);
  return g_waiting > 120;
}

bool Install() {
  return g_shader.Set(0x22A3308, OnCreateShader) && g_create_view.Set(0x22A32D0, OnCreateView) && g_destroy_view.Set(0x22A3360, OnDestroyView) && g_create_frame.Set(0x22A32B8, OnCreateFrame) && g_destroy_frame.Set(0x22A3350, OnDestroyFrame) &&
         g_allocate.Set(0x22A30E8, OnAllocate) && g_free.Set(0x22A33F8, OnFree) && g_reset.Set(0x22A34E0, OnReset) && g_destroy_pool.Set(0x22A3328, OnDestroyPool) && g_update.Set(0x22A3508, OnUpdate) &&
         g_viewport.Set(0x22A3250, OnViewport) && g_scissor.Set(0x22A3230, OnScissor) && g_end.Set(0x22A31C0, OnEnd) && g_clear.Set(0x22A3158, OnClear) && g_clear_part.Set(0x22A3148, OnClearPart);
}
void Stop() {
  g_stopping = true;
  for (int i = 0; i < 100 && !g_stopped && g_larges; ++i) Sleep(10);
}
void Restore() {
  g_shader.Restore(), g_create_view.Restore(), g_destroy_view.Restore(), g_create_frame.Restore(), g_destroy_frame.Restore();
  g_allocate.Restore(), g_free.Restore(), g_reset.Restore(), g_destroy_pool.Restore(), g_update.Restore();
  g_viewport.Restore(), g_scissor.Restore(), g_end.Restore(), g_clear.Restore(), g_clear_part.Restore();
}
std::string Describe() {
  std::lock_guard lock(g_lock);
  int places = 0, ours = 0;
  for (auto& [set, all] : g_places)
    for (const Place& p : all)
      if (g_shadows.contains(p.image)) ++places, ours += p.ours;
  std::string out = "shadows: views " + std::to_string(g_views.size()) + " frames " + std::to_string(g_frames.size()) + " sets " + std::to_string(g_pool_of.size()) + " places " + std::to_string(places) + " ours " +
                    std::to_string(ours) + (g_failed ? " no room for " + std::to_string(g_failed) : "") + " waiting " + std::to_string(g_waiting) + " shaders " + std::to_string(g_measured) + " of " + std::to_string(g_modules) + "\n";
  for (auto& [image, s] : g_shadows)
    out += "  " + std::to_string(s.side) + " format " + std::to_string(s.depth) + "/" + std::to_string(s.colour) + " painted " + std::to_string(g_shown - s.painted) + " ago" +
           (s.large ? " times " + std::to_string(s.large->times) + (s.large->ready ? " ready" : " not ready") + (s.large->missed ? " missed" : "") : "") + "\n";
  return out;
}
}  // namespace dolly::shadows
