#include "plugin/effects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <map>
#include <mutex>
#include <vector>

#include "core/math.h"
#include "plugin/shadows.h"
#include "shaders/compiled.h"

namespace dolly::effects {
namespace {
constexpr VkFormat kLight = VK_FORMAT_R16G16B16A16_SFLOAT;
struct Picture {
  VkImage image = VK_NULL_HANDLE;
  VkDeviceMemory memory = VK_NULL_HANDLE;
  VkImageView view = VK_NULL_HANDLE;
  VkFramebuffer frame = VK_NULL_HANDLE;
  VkExtent2D size{};
};

// ---- what the title's thread asks for
std::mutex g_asking;
Settings g_asked;
std::shared_ptr<const Lut> g_asked_lut;
bool g_new_lut = false;

// ---- the game's depth. It is found where the game turns its many-sampled depth into a plain picture, and copied right there.
std::mutex g_depth_lock;
Picture g_depth;
VkExtent2D g_depth_wanted{};
std::uint64_t g_biggest = 0, g_needed = 0;  // pixels: of this frame's largest depth picture, and of the last frame's
std::uint64_t g_copies = 0;
// ---- the game's own finished picture, when that is larger than the window. Kept only while a file is made of it.
Picture g_big;
VkExtent2D g_big_wanted{};
std::uint64_t g_big_copies = 0;
std::atomic<bool> g_big_on{false};
std::atomic<bool> g_copying{false};
struct Watching {
  VkCommandBuffer commands = VK_NULL_HANDLE;
  VkImage image = VK_NULL_HANDLE;
  VkExtent2D size{};
  int step = 0;
};
thread_local Watching t_watch;
Slot<PFN_vkCmdPipelineBarrier> g_barrier;
Slot<PFN_vkCmdBeginRenderPass> g_begin;
Slot<PFN_vkCmdBlitImage> g_blit;
Slot<PFN_vkCreateSampler> g_sampler;
std::atomic<int> g_slant{0};
std::atomic<int> g_slanted{0};
std::atomic<std::uint64_t> g_screen{0};

VkImageMemoryBarrier Turn(VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags before, VkAccessFlags after) {
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr, before, after, from, to, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, image, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
  return b;
}
constexpr VkImageLayout kRead = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kSource = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, kDest = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;

#ifdef DOLLY_DEV
std::string g_seen, g_seen_before;  // the pictures found in one frame
int g_nth = 0, g_only = -1;
std::map<std::string, int> g_samplers;
#endif

void CopyDepth(VkCommandBuffer commands, VkImage from, VkExtent2D size) {
  std::lock_guard lock(g_depth_lock);
#ifdef DOLLY_DEV
  char text[64];
  std::snprintf(text, sizeof text, "%ux%u %llx t%lu; ", size.width, size.height, reinterpret_cast<unsigned long long>(from), GetCurrentThreadId());
  g_seen += text;
  if (g_only >= 0 && g_nth++ != g_only) return;
#endif
  // The whole picture's depth, not the little ones the game makes for its own glow and fog afterwards.
  const std::uint64_t pixels = std::uint64_t{size.width} * size.height;
  g_biggest = std::max(g_biggest, pixels);
  if (pixels < g_needed) return;
  g_depth_wanted = size;
  if (!g_depth.image || g_depth.size.width != size.width || g_depth.size.height != size.height) return;
  constexpr VkPipelineStageFlags kShade = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  const VkImageMemoryBarrier before[2] = {Turn(from, kRead, kSource, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT),
                                          Turn(g_depth.image, VK_IMAGE_LAYOUT_UNDEFINED, kDest, 0, VK_ACCESS_TRANSFER_WRITE_BIT)};
  g_barrier.original(commands, kShade, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 2, before);
  VkImageCopy all{};
  all.srcSubresource = all.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  all.extent = {size.width, size.height, 1};
  vk.vkCmdCopyImage(commands, from, kSource, g_depth.image, kDest, 1, &all);
  const VkImageMemoryBarrier after[2] = {Turn(from, kSource, kRead, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT),
                                         Turn(g_depth.image, kDest, kRead, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT)};
  g_barrier.original(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 2, after);
  ++g_copies;
}

void CopyBig(VkCommandBuffer commands, VkImage from, VkImageLayout layout, const VkImageBlit& part, VkExtent2D size) {
  std::lock_guard lock(g_depth_lock);
  g_big_wanted = size;
  if (!g_big.image || g_big.size.width != size.width || g_big.size.height != size.height) return;
  constexpr VkPipelineStageFlags kUsed = VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
  VkImageMemoryBarrier turn = Turn(g_big.image, VK_IMAGE_LAYOUT_UNDEFINED, kDest, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
  g_barrier.original(commands, kUsed, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &turn);
  VkImageBlit all = part;
  all.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  // The same way round as it goes to the window.
  const bool left = part.dstOffsets[1].x < part.dstOffsets[0].x, up = part.dstOffsets[1].y < part.dstOffsets[0].y;
  const int w = static_cast<int>(size.width), h = static_cast<int>(size.height);
  all.dstOffsets[0] = {left ? w : 0, up ? h : 0, 0}, all.dstOffsets[1] = {left ? 0 : w, up ? 0 : h, 1};
  g_blit.original(commands, from, layout, g_big.image, kDest, 1, &all, VK_FILTER_NEAREST);
  turn = Turn(g_big.image, kDest, kSource, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
  g_barrier.original(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &turn);
  ++g_big_copies;
}

void VKAPI_CALL OnBarrier(VkCommandBuffer commands, VkPipelineStageFlags from, VkPipelineStageFlags to, VkDependencyFlags flags, std::uint32_t memories, const VkMemoryBarrier* memory,
                          std::uint32_t buffers, const VkBufferMemoryBarrier* buffer, std::uint32_t images, const VkImageMemoryBarrier* image) {
  Inside inside;
  g_barrier.original(commands, from, to, flags, memories, memory, buffers, buffer, images, image);
  shadows::Barrier(commands, from, to, images, image);
  Watching& w = t_watch;
  if (images != 1 || !g_copying.load(std::memory_order_relaxed)) return;
  if ((image->subresourceRange.aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT) && image->newLayout == kRead) {
    w = {commands, VK_NULL_HANDLE, {}, 1};
  } else if (w.commands != commands) {
    return;
  } else if (w.step == 1) {
    w.image = image->image;
    w.step = image->newLayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL ? 2 : 0;
  } else if (w.step == 3 && image->image == w.image) {
    w.step = 0;
    if (image->newLayout == kRead && w.size.width > w.size.height + w.size.height / 5) CopyDepth(commands, w.image, w.size);  // shadows are square
  }
}
void VKAPI_CALL OnBeginPass(VkCommandBuffer commands, const VkRenderPassBeginInfo* info, VkSubpassContents contents) {
  Inside inside;
  if (!shadows::Begin(commands, info, contents)) g_begin.original(commands, info, contents);
  if (Watching& w = t_watch; w.step && w.commands == commands) {
    w.step = w.step == 2 ? 3 : 0;
    w.size = info->renderArea.extent;
  }
}

// The game can draw its picture bigger than the window. It then keeps only every other pixel; the mean of them all is what smooths it.
void VKAPI_CALL OnBlit(VkCommandBuffer commands, VkImage from, VkImageLayout from_layout, VkImage to, VkImageLayout to_layout, std::uint32_t count, const VkImageBlit* parts, VkFilter filter) {
  Inside inside;
  if (count == 1 && filter == VK_FILTER_NEAREST && (parts->srcSubresource.aspectMask & VK_IMAGE_ASPECT_COLOR_BIT)) {
    const std::uint64_t screen = g_screen.load(std::memory_order_relaxed);
    const auto size = [](const VkOffset3D (&o)[2]) { return VkOffset3D{std::abs(o[1].x - o[0].x), std::abs(o[1].y - o[0].y), 1}; };
    const VkOffset3D big = size(parts->srcOffsets), little = size(parts->dstOffsets);
    if (big.x > little.x && big.y > little.y && (little.x == static_cast<int>(screen >> 32) || little.y == static_cast<int>(screen & 0xFFFFFFFF))) {
      filter = VK_FILTER_LINEAR;
      if (g_big_on.load(std::memory_order_relaxed)) CopyBig(commands, from, from_layout, *parts, {static_cast<std::uint32_t>(big.x), static_cast<std::uint32_t>(big.y)});
    }
  }
  g_blit.original(commands, from, from_layout, to, to_layout, count, parts, filter);
}

// The game makes a sampler once and keeps it. Those for pictures with smaller copies of themselves are what the world is painted with.
VkResult VKAPI_CALL OnCreateSampler(VkDevice device, const VkSamplerCreateInfo* info, const VkAllocationCallbacks* allocator, VkSampler* sampler) {
  Inside inside;
  VkSamplerCreateInfo c = *info;
#ifdef DOLLY_DEV
  {
    char text[160];
    std::snprintf(text, sizeof text, "min %d mag %d mip %d lod %g to %g bias %g slant %u %g compare %u\n", c.minFilter, c.magFilter, c.mipmapMode, c.minLod, c.maxLod, c.mipLodBias, c.anisotropyEnable, c.maxAnisotropy, c.compareEnable);
    std::lock_guard lock(g_depth_lock);
    ++g_samplers[text];
  }
#endif
  if (g_slant && c.minFilter == VK_FILTER_LINEAR && c.magFilter == VK_FILTER_LINEAR && !c.compareEnable && !c.unnormalizedCoordinates && c.maxLod >= 1 && c.maxLod <= 16) {
    c.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    c.anisotropyEnable = VK_TRUE;
    c.maxAnisotropy = 16;
    if (g_slant > 1) c.mipLodBias -= 0.7f;
    if (const VkResult r = g_sampler.original(device, &c, allocator, sampler); Ok(r)) return ++g_slanted, r;
  }
  return g_sampler.original(device, info, allocator, sampler);
}

// ---- the presenting thread's side
Target g_on{};
VkSampler g_smooth = VK_NULL_HANDLE, g_exact = VK_NULL_HANDLE;
VkDescriptorSetLayout g_layout = VK_NULL_HANDLE;
VkDescriptorPool g_pool = VK_NULL_HANDLE;
VkPipelineLayout g_shape = VK_NULL_HANDLE;
VkRenderPass g_pass = VK_NULL_HANDLE;  // draws light
VkRenderPass g_more_pass = VK_NULL_HANDLE;  // draws more light on what is there
VkRenderPass g_file_pass = VK_NULL_HANDLE;  // draws what goes to a file: the same as the target's, but on a picture that is never shown
enum Kind { kSmooth, kShade, kWorld, kLens, kFill, kRays, kGlow, kGrade, kSmoothFile, kGradeFile, kKinds };
VkPipeline g_draws[kKinds] = {};
enum Set { kSteps, kCorners, kDistant, kLensPicture, kLensFog, kClose, kRaysPicture, kRaysFog, kRaysSoft, kGlowPicture, kGlowFog, kGlowLens, kGlowAcross, kGlowDown, kWideFrom, kWideAcross, kWideDown,
           kGradePicture, kGradeFog, kGradeLens, kSets };
Picture g_table;
int g_shared = 1;  // counts up when the depth or the table are other ones, which every set has to be told
// Everything that has the size of the picture. One for the window, and one for files larger than it.
struct Stage {
  Picture copy, shaded, fogged, gathered, light, glows[2], wides[2], rays[2], out;
  VkDescriptorSet sets[kSets] = {};
  int told = 0;
  auto All() { return std::array{&copy, &shaded, &fogged, &gathered, &light, &glows[0], &glows[1], &wides[0], &wides[1], &rays[0], &rays[1], &out}; }
} g_window, g_file;
VkBuffer g_upload = VK_NULL_HANDLE;
VkDeviceMemory g_upload_memory = VK_NULL_HANDLE;
bool g_table_waiting = false;  // its colours are still on their way
int g_table_size = 0;
bool g_broken = false;
struct Old {
  Picture picture;
  std::uint64_t until;
};
std::vector<Old> g_old;  // depth pictures the game's own thread may still be drawing with
std::uint64_t g_big_since = 0, g_big_used = 0;
std::uint64_t g_presents = 0, g_depth_since = 0, g_depth_last = 0, g_copies_before = 0;

bool Memory(const VkMemoryRequirements& need, VkMemoryPropertyFlags kind, VkDeviceMemory& out) {
  VkPhysicalDeviceMemoryProperties has;
  vk.vkGetPhysicalDeviceMemoryProperties(g_on.gpu, &has);
  for (std::uint32_t i = 0; i < has.memoryTypeCount; ++i)
    if ((need.memoryTypeBits >> i & 1) && (has.memoryTypes[i].propertyFlags & kind) == kind) {
      const VkMemoryAllocateInfo m{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, need.size, i};
      return Ok(vk.vkAllocateMemory(g_on.device, &m, nullptr, &out));
    }
  return false;
}

void Free(Picture& p) {
  if (p.frame) vk.vkDestroyFramebuffer(g_on.device, p.frame, nullptr);
  if (p.view) vk.vkDestroyImageView(g_on.device, p.view, nullptr);
  if (p.image) vk.vkDestroyImage(g_on.device, p.image, nullptr);
  if (p.memory) vk.vkFreeMemory(g_on.device, p.memory, nullptr);
  p = {};
}

bool Make(Picture& p, VkFormat format, VkExtent2D size, VkImageUsageFlags usage, std::uint32_t deep = 0, VkRenderPass pass = VK_NULL_HANDLE) {
  VkImageCreateInfo c{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  c.imageType = deep ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
  c.format = format;
  c.extent = {size.width, size.height, std::max(deep, 1u)};
  c.mipLevels = c.arrayLayers = 1;
  c.samples = VK_SAMPLE_COUNT_1_BIT;
  c.usage = usage | VK_IMAGE_USAGE_SAMPLED_BIT;
  p.size = size;
  if (!Ok(vk.vkCreateImage(g_on.device, &c, nullptr, &p.image))) return false;
  VkMemoryRequirements need;
  vk.vkGetImageMemoryRequirements(g_on.device, p.image, &need);
  if (!Memory(need, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, p.memory) || !Ok(vk.vkBindImageMemory(g_on.device, p.image, p.memory, 0))) return false;
  VkImageViewCreateInfo v{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  v.image = p.image;
  v.viewType = deep ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
  v.format = format;
  v.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  if (!Ok(vk.vkCreateImageView(g_on.device, &v, nullptr, &p.view))) return false;
  if (!(usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) return true;
  VkFramebufferCreateInfo f{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
  f.renderPass = pass ? pass : g_pass;
  f.attachmentCount = 1;
  f.pAttachments = &p.view;
  f.width = size.width, f.height = size.height, f.layers = 1;
  return Ok(vk.vkCreateFramebuffer(g_on.device, &f, nullptr, &p.frame));
}

bool MakePass(VkFormat format, VkImageLayout before, VkImageLayout after, VkRenderPass& out) {
  const VkAttachmentDescription a{0, format, VK_SAMPLE_COUNT_1_BIT, before == VK_IMAGE_LAYOUT_UNDEFINED ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE,
                                  VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, before, after};
  const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub{};
  sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  sub.colorAttachmentCount = 1;
  sub.pColorAttachments = &ref;
  constexpr VkPipelineStageFlags kOut = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, kShading = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, kMove = VK_PIPELINE_STAGE_TRANSFER_BIT;
  const VkSubpassDependency order[2] = {{VK_SUBPASS_EXTERNAL, 0, kOut | kShading | kMove, kOut | kShading, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT, 0},
                                        {0, VK_SUBPASS_EXTERNAL, kOut, kShading | kMove, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT, 0}};
  VkRenderPassCreateInfo c{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  c.attachmentCount = c.subpassCount = 1;
  c.pAttachments = &a;
  c.pSubpasses = &sub;
  c.dependencyCount = 2;
  c.pDependencies = order;
  return Ok(vk.vkCreateRenderPass(g_on.device, &c, nullptr, &out));
}

template <std::size_t N>
VkShaderModule Module(const std::uint32_t (&code)[N]) {
  const VkShaderModuleCreateInfo c{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof code, code};
  VkShaderModule m = VK_NULL_HANDLE;
  vk.vkCreateShaderModule(g_on.device, &c, nullptr, &m);
  return m;
}
bool MakePipeline(VkShaderModule vertex, VkShaderModule pixel, VkRenderPass pass, VkPipeline& out) {
  if (!vertex || !pixel) return false;
  VkPipelineShaderStageCreateInfo stages[2] = {{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertex, "main", nullptr},
                                               {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, pixel, "main", nullptr}};
  const VkPipelineVertexInputStateCreateInfo none{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  const VkPipelineInputAssemblyStateCreateInfo triangle{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, nullptr, 0, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, VK_FALSE};
  const VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
  VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  raster.lineWidth = 1;
  VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState plain{};
  plain.colorWriteMask = 0xF;
  VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  blend.attachmentCount = 1;
  blend.pAttachments = &plain;
  constexpr VkDynamicState moving[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  const VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, nullptr, 0, 2, moving};
  VkGraphicsPipelineCreateInfo c{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  c.stageCount = 2;
  c.pStages = stages;
  c.pVertexInputState = &none;
  c.pInputAssemblyState = &triangle;
  c.pViewportState = &view;
  c.pRasterizationState = &raster;
  c.pMultisampleState = &samples;
  c.pColorBlendState = &blend;
  c.pDynamicState = &dynamic;
  c.layout = g_shape;
  c.renderPass = pass;
  return Ok(vk.vkCreateGraphicsPipelines(g_on.device, VK_NULL_HANDLE, 1, &c, nullptr, &out));
}

constexpr std::uint32_t kBound = 5;
// What does not depend on the picture's size.
bool MakeFixed() {
  VkSamplerCreateInfo s{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  s.addressModeU = s.addressModeV = s.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  if (!Ok(vk.vkCreateSampler(g_on.device, &s, nullptr, &g_exact))) return false;
  s.magFilter = s.minFilter = VK_FILTER_LINEAR;
  if (!Ok(vk.vkCreateSampler(g_on.device, &s, nullptr, &g_smooth))) return false;
  VkDescriptorSetLayoutBinding b[kBound];
  for (std::uint32_t i = 0; i < kBound; ++i) b[i] = {i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
  const VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, nullptr, 0, kBound, b};
  const VkDescriptorPoolSize room{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 2 * kBound * kSets};
  const VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, nullptr, 0, 2 * kSets, 1, &room};
  if (!Ok(vk.vkCreateDescriptorSetLayout(g_on.device, &layout, nullptr, &g_layout)) || !Ok(vk.vkCreateDescriptorPool(g_on.device, &pool, nullptr, &g_pool))) return false;
  VkDescriptorSetLayout all[kSets];
  std::fill(std::begin(all), std::end(all), g_layout);
  const VkDescriptorSetAllocateInfo sets{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, nullptr, g_pool, kSets, all};
  const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128};
  const VkPipelineLayoutCreateInfo shape{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1, &g_layout, 1, &push};
  if (!Ok(vk.vkAllocateDescriptorSets(g_on.device, &sets, g_window.sets)) || !Ok(vk.vkAllocateDescriptorSets(g_on.device, &sets, g_file.sets)) ||
      !Ok(vk.vkCreatePipelineLayout(g_on.device, &shape, nullptr, &g_shape)) || !MakePass(kLight, VK_IMAGE_LAYOUT_UNDEFINED, kRead, g_pass) || !MakePass(kLight, kRead, kRead, g_more_pass) ||
      !MakePass(g_on.format, VK_IMAGE_LAYOUT_UNDEFINED, kSource, g_file_pass))
    return false;
  const VkShaderModule screen = Module(shaders::kScreen), modules[] = {Module(shaders::kSmooth), Module(shaders::kShade), Module(shaders::kWorld), Module(shaders::kLens),
                                                                        Module(shaders::kFill),   Module(shaders::kRays),  Module(shaders::kGlow),  Module(shaders::kGrade)};
  bool ok = true;
  // The first and the last draw on the finished picture, the others light.
  for (int i = 0; i <= kGrade; ++i) ok = ok && MakePipeline(screen, modules[i], i == kSmooth || i == kGrade ? g_on.pass : g_pass, g_draws[i]);
  ok = ok && MakePipeline(screen, modules[kSmooth], g_file_pass, g_draws[kSmoothFile]) && MakePipeline(screen, modules[kGrade], g_file_pass, g_draws[kGradeFile]);
  for (VkShaderModule m : modules)
    if (m) vk.vkDestroyShaderModule(g_on.device, m, nullptr);
  if (screen) vk.vkDestroyShaderModule(g_on.device, screen, nullptr);
  return ok;
}

std::uint16_t Half(float v) {  // 0 to 1 only
  if (v < 6.2e-5f) return 0;
  std::uint32_t bits;
  std::memcpy(&bits, &v, 4);
  return static_cast<std::uint16_t>(((bits + 0x1000) >> 13) - (112 << 10));
}

bool MakeTable(const Lut* lut) {
  Free(g_table);
  if (g_upload) vk.vkDestroyBuffer(g_on.device, g_upload, nullptr);
  if (g_upload_memory) vk.vkFreeMemory(g_on.device, g_upload_memory, nullptr);
  g_upload = VK_NULL_HANDLE, g_upload_memory = VK_NULL_HANDLE;
  const std::uint32_t n = lut ? static_cast<std::uint32_t>(lut->size) : 1;
  g_table_size = lut ? lut->size : 0;
  if (!Make(g_table, kLight, {n, n}, VK_IMAGE_USAGE_TRANSFER_DST_BIT, n)) return false;
  VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  b.size = VkDeviceSize{8} * n * n * n;
  b.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
  if (!Ok(vk.vkCreateBuffer(g_on.device, &b, nullptr, &g_upload))) return false;
  VkMemoryRequirements need;
  vk.vkGetBufferMemoryRequirements(g_on.device, g_upload, &need);
  void* at = nullptr;
  if (!Memory(need, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, g_upload_memory) || !Ok(vk.vkBindBufferMemory(g_on.device, g_upload, g_upload_memory, 0)) ||
      !Ok(vk.vkMapMemory(g_on.device, g_upload_memory, 0, VK_WHOLE_SIZE, 0, &at)))
    return false;
  auto* out = static_cast<std::uint16_t*>(at);
  for (std::size_t i = 0; i < std::size_t{n} * n * n; ++i)
    for (int c = 0; c < 4; ++c) *out++ = Half(c == 3 ? 1 : lut ? lut->values[i * 3 + c] : 0);
  return g_table_waiting = true;
}

struct Seen {
  const Picture& picture;
  VkSampler how;
};
void Point(VkDescriptorSet set, std::initializer_list<Seen> seen) {
  VkDescriptorImageInfo images[kBound];
  std::fill(std::begin(images), std::end(images), VkDescriptorImageInfo{g_smooth, g_table.view, kRead});
  std::transform(seen.begin(), seen.end(), images, [](const Seen& s) { return VkDescriptorImageInfo{s.how, s.picture.view, kRead}; });
  const VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set, 0, 0, kBound, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, images, nullptr, nullptr};
  vk.vkUpdateDescriptorSets(g_on.device, 1, &w, 0, nullptr);
}

// Nothing of Dolly's is being drawn when this returns, so its pictures can be replaced.
bool Ready(const Target& on, const std::shared_ptr<const Lut>& lut, bool new_lut, Stage& st) {
  const VkExtent2D size = on.size;
  bool resting = false;
  const auto rest = [&] {
    if (!resting) vk.vkQueueWaitIdle(on.queue);
    resting = true;
  };
  if (!g_draws[kGrade] && !MakeFixed()) return false;
  if (!st.copy.image || st.copy.size.width != size.width || st.copy.size.height != size.height) {
    rest();
    for (Picture* p : st.All()) Free(*p);
    const auto part = [&](std::uint32_t n) { return VkExtent2D{std::max(size.width / n, 1u), std::max(size.height / n, 1u)}; };
    constexpr VkImageUsageFlags kDrawn = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (!Make(st.copy, on.format, size, VK_IMAGE_USAGE_TRANSFER_DST_BIT) || !Make(st.fogged, kLight, size, kDrawn) || !Make(st.gathered, kLight, size, kDrawn) || !Make(st.light, kLight, size, kDrawn) ||
        !Make(st.shaded, kLight, part(2), kDrawn))
      return false;
    // Light spreads as far in a large picture as in a small one, seen as a whole.
    const std::uint32_t window = static_cast<std::uint32_t>(g_screen.load()), little = &st == &g_window || !window ? 4u : std::max(4u, (4 * size.height + window / 2) / window);
    for (int i = 0; i < 2; ++i)
      if (!Make(st.glows[i], kLight, part(little), kDrawn) || !Make(st.rays[i], kLight, part(little), kDrawn) || !Make(st.wides[i], kLight, part(4 * little), kDrawn)) return false;
    if (&st == &g_file && !Make(st.out, on.format, size, kDrawn | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0, g_file_pass)) return false;
    st.told = 0;
  }
  if (new_lut || !g_table.image) {
    rest();
    if (!MakeTable(lut.get())) return false;
    ++g_shared;
  }
  {
    std::lock_guard lock(g_depth_lock);
    const VkExtent2D want = g_depth_wanted.width ? g_depth_wanted : VkExtent2D{1, 1};
    if (!g_depth.image || g_depth.size.width != want.width || g_depth.size.height != want.height) {
      rest();
      if (g_depth.image) g_old.push_back({g_depth, g_presents + 30});
      g_depth = {};
      g_copies = g_depth_since = 0;
      ++g_shared;
      if (!Make(g_depth, VK_FORMAT_R32_SFLOAT, want, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) return false;
    }
    // The first copy may still wait to be drawn when it is first seen here.
    if (g_copies && !g_depth_since) g_depth_since = g_presents;
    if (std::exchange(g_copies_before, g_copies) != g_copies) g_depth_last = g_presents;
  }
  if (st.told != g_shared) {
    rest();
    st.told = g_shared;
    const Seen depth{g_depth, g_exact}, copy{st.copy, g_exact}, soft{st.copy, g_smooth}, fogged{st.fogged, g_exact}, glow{st.glows[0], g_smooth}, table{g_table, g_smooth}, wide{st.wides[0], g_smooth}, rays{st.rays[1], g_smooth};
    Point(st.sets[kSteps], {soft});
    Point(st.sets[kCorners], {soft, depth});
    Point(st.sets[kDistant], {copy, depth, {st.shaded, g_exact}});
    Point(st.sets[kLensPicture], {copy, depth});
    Point(st.sets[kLensFog], {fogged, depth});
    Point(st.sets[kClose], {{st.gathered, g_smooth}});
    Point(st.sets[kRaysPicture], {soft, depth});
    Point(st.sets[kRaysFog], {{st.fogged, g_smooth}, depth});
    Point(st.sets[kRaysSoft], {{st.rays[0], g_smooth}, depth});
    Point(st.sets[kGlowPicture], {soft});
    Point(st.sets[kGlowFog], {{st.fogged, g_smooth}});
    Point(st.sets[kGlowLens], {{st.light, g_smooth}});
    Point(st.sets[kGlowAcross], {glow});
    Point(st.sets[kGlowDown], {{st.glows[1], g_smooth}});
    Point(st.sets[kWideFrom], {glow});
    Point(st.sets[kWideAcross], {wide});
    Point(st.sets[kWideDown], {{st.wides[1], g_smooth}});
    Point(st.sets[kGradePicture], {soft, glow, table, wide, rays});
    Point(st.sets[kGradeFog], {{st.fogged, g_smooth}, glow, table, wide, rays});
    Point(st.sets[kGradeLens], {{st.light, g_smooth}, glow, table, wide, rays});
  }
  return true;
}

template <class C>
void Fill(VkCommandBuffer commands, VkRenderPass pass, VkFramebuffer frame, VkExtent2D size, VkPipeline pipeline, VkDescriptorSet set, const C& constants, const VkRect2D* part = nullptr) {
  static_assert(sizeof(C) <= 128);
  VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  begin.renderPass = pass;
  begin.framebuffer = frame;
  begin.renderArea = part ? *part : VkRect2D{{}, size};
  vk.vkCmdBeginRenderPass(commands, &begin, VK_SUBPASS_CONTENTS_INLINE);
  vk.vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
  vk.vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, g_shape, 0, 1, &set, 0, nullptr);
  const VkViewport view{0, 0, static_cast<float>(size.width), static_cast<float>(size.height), 0, 1};
  vk.vkCmdSetViewport(commands, 0, 1, &view);
  vk.vkCmdSetScissor(commands, 0, 1, &begin.renderArea);
  vk.vkCmdPushConstants(commands, g_shape, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof constants, &constants);
  vk.vkCmdDraw(commands, 3, 1, 0, 0);
  vk.vkCmdEndRenderPass(commands);
}

// Two numbers from -1 to 1 in the room of one.
std::uint32_t Pair(float a, float b) {
  const auto one = [](float v) { return static_cast<std::uint32_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::lround(std::clamp(v, -1.f, 1.f) * 32767)))); };
  return one(a) | one(b) << 16;
}

constexpr VkPipelineStageFlags kShading = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, kMoving = VK_PIPELINE_STAGE_TRANSFER_BIT, kPainting = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
// Copies a picture and leaves it as it was.
void Keep(VkCommandBuffer commands, VkImage image, VkImageLayout layout, const Picture& to) {
  constexpr VkAccessFlags kDrawn = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  const VkImageMemoryBarrier before[2] = {Turn(to.image, VK_IMAGE_LAYOUT_UNDEFINED, kDest, 0, VK_ACCESS_TRANSFER_WRITE_BIT), Turn(image, layout, kSource, kDrawn | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT)};
  vk.vkCmdPipelineBarrier(commands, kPainting | kMoving | kShading, kMoving, 0, 0, nullptr, 0, nullptr, 2, before);
  VkImageCopy all{};
  all.srcSubresource = all.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  all.extent = {to.size.width, to.size.height, 1};
  vk.vkCmdCopyImage(commands, image, kSource, to.image, kDest, 1, &all);
  const VkImageMemoryBarrier after[2] = {Turn(to.image, kDest, kRead, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT), Turn(image, kSource, layout, VK_ACCESS_TRANSFER_READ_BIT, kDrawn)};
  vk.vkCmdPipelineBarrier(commands, kMoving, kShading | kPainting, 0, 0, nullptr, 0, nullptr, 2, after);
}
}  // namespace

void Set(const Settings& settings) {
  std::lock_guard lock(g_asking);
  g_asked = settings;
  g_copying = settings.active && (settings.focus || settings.fog || settings.shaded > 0 || settings.bounce > 0 || settings.look.rays > 0);
}
void SetLut(std::shared_ptr<const Lut> lut) {
  std::lock_guard lock(g_asking);
  g_asked_lut = std::move(lut);
  g_new_lut = true;
}
void KeepBig(bool on) { g_big_on = on; }
bool Wanted() {
  std::lock_guard lock(g_asking);
  return g_asked.active && !g_broken;
}
bool DepthSeen() {
  std::lock_guard lock(g_depth_lock);
  return g_depth_since != 0;
}

void SetScreen(int width, int height) { g_screen = static_cast<std::uint64_t>(width) << 32 | static_cast<std::uint32_t>(height); }
bool Install() { return g_barrier.Set(0x22A31E0, OnBarrier) && g_begin.Set(0x22A3118, OnBeginPass) && g_blit.Set(0x22A3140, OnBlit) && g_sampler.Set(0x22A32F8, OnCreateSampler); }
void SetSlant(int sharp) { g_slant = sharp; }
int Slanted() { return g_slanted; }
void Restore() {
  g_copying = g_big_on = false;
  g_barrier.Restore();
  g_begin.Restore();
  g_blit.Restore();
  g_sampler.Restore();
}

namespace {
// Draws everything that is asked for. The picture comes from `image`, and goes to `frame` with `pass`.
void Paint(const Target& on, Stage& st, const Settings& s, VkCommandBuffer& commands, VkImage image, VkImageLayout layout, VkRenderPass pass, VkFramebuffer frame, VkImage drawn, VkImageLayout drawn_layout, const Next* next = nullptr) {
  const Look& look = s.look;
  const float wide = static_cast<float>(on.size.width), high = static_cast<float>(on.size.height), window = static_cast<float>(g_screen.load() & 0xFFFFFFFF);
  const float larger = &st == &g_file && window > 0 ? std::max(1.f, high / window) : 1;  // than the window
  if (g_table_waiting) {
    g_table_waiting = false;
    VkImageMemoryBarrier turn = Turn(g_table.image, VK_IMAGE_LAYOUT_UNDEFINED, kDest, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
    vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, kMoving, 0, 0, nullptr, 0, nullptr, 1, &turn);
    VkBufferImageCopy all{};
    all.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    all.imageExtent = {g_table.size.width, g_table.size.height, g_table.size.width};
    vk.vkCmdCopyBufferToImage(commands, g_upload, g_table.image, kDest, 1, &all);
    turn = Turn(g_table.image, kDest, kRead, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    vk.vkCmdPipelineBarrier(commands, kMoving, kShading, 0, 0, nullptr, 0, nullptr, 1, &turn);
  }
  // What a shader could read has to be readable, also when nothing was drawn there.
  const auto idle = [&](const Picture& p) {
    const VkImageMemoryBarrier b = Turn(p.image, VK_IMAGE_LAYOUT_UNDEFINED, kRead, 0, VK_ACCESS_SHADER_READ_BIT);
    vk.vkCmdPipelineBarrier(commands, kPainting | kShading, kShading, 0, 0, nullptr, 0, nullptr, 1, &b);
  };
  const auto draw = [&](const Picture& to, Kind kind, Set set, const auto& c) { Fill(commands, g_pass, to.frame, to.size, g_draws[kind], st.sets[set], c); };
  const auto cut = [&] { if (next) commands = (*next)(commands); };
  Keep(commands, image, layout, st.copy);  // the picture as the game finished it
  if (s.smooth) {
    const float c[2] = {1 / wide, 1 / high};
    Fill(commands, pass, frame, on.size, g_draws[&st == &g_file ? kSmoothFile : kSmooth], st.sets[kSteps], c);
    Keep(commands, drawn, drawn_layout, st.copy);
    cut();
  }

  // A flat menu draws no depth: what is left is from the scene before it.
  const bool depth = g_depth_since && g_presents > g_depth_since + 4 && g_presents < g_depth_last + 10, lens = s.focus && depth, shade = (s.shaded > 0 || s.bounce > 0) && depth, world = shade || (s.fog && depth);
  const float unproject[2] = {1 / s.far_plane - 1 / s.near_plane, 1 / s.near_plane}, half = std::tan(std::clamp(s.fov, 5.f, 150.f) * kPi / 360);
  if (shade) {
    const float c[7] = {unproject[0], unproject[1], half, half * high / wide, 1.f / g_depth.size.width, 1.f / g_depth.size.height, s.bounce > 0 ? 1.f : 0.f};
    draw(st.shaded, kShade, kCorners, c);
    cut();
  } else if (world) {
    idle(st.shaded);
  }
  if (world) {
    const World& w = look.world;
    const float c[11] = {w.fog_colour[0], w.fog_colour[1], w.fog_colour[2], s.fog ? w.fog_strength : 0, unproject[0], unproject[1], half, half * high / wide, w.fog_distance, shade ? s.shaded : 0, shade ? s.bounce * 1.6f : 0};
    draw(st.fogged, kWorld, kDistant, c);
    cut();
  }
  if (lens) {
    struct {
      float texel[2], unproject[2], focus, circle, limit, grow, space, zone, front, back, shape, lights, scale;
    } c;
    c.texel[0] = 1 / wide, c.texel[1] = 1 / high;
    c.unproject[0] = unproject[0], c.unproject[1] = unproject[1];
    c.focus = std::max(s.distance, 0.1f);
    // A full-frame camera: 36 mm wide, with the lens that gives this field of view.
    const float length = 18 / half, sharp = std::max(c.focus * 1000, length * 1.5f);
    c.circle = length * length / (look.aperture * (sharp - length)) / 36 * wide / 2;
    const float most = 0.045f * high;  // of the picture's height
    c.zone = std::max(look.zone, 0.f), c.front = look.front, c.back = look.back, c.shape = std::round(look.shape), c.lights = look.lights, c.scale = larger;
    // Things nearer than the focus can blur more than what is far away.
    c.limit = std::min(most, std::max({c.circle * look.back, 3 * look.front * std::max(c.circle, 1.f), 1.f}));
    c.grow = std::max(0.5f, c.limit * c.limit / (&st == &g_file ? 480 : 360));
    c.space = 2.5f * std::sqrt(c.grow);
    // By far the most work of all: in the file's picture strip by strip.
    const float steps = wide * high * c.limit * c.limit / (2 * c.grow);
    const std::uint32_t strips = next ? std::clamp(static_cast<std::uint32_t>(steps / 2.5e8f) + 1, 1u, 16u) : 1;
    for (std::uint32_t i = 0; i < strips; ++i) {
      const std::uint32_t from = on.size.height * i / strips, to = on.size.height * (i + 1) / strips;
      const VkRect2D strip{{0, static_cast<std::int32_t>(from)}, {on.size.width, to - from}};
      Fill(commands, i ? g_more_pass : g_pass, st.gathered.frame, on.size, g_draws[kLens], st.sets[world ? kLensFog : kLensPicture], c, &strip);
      cut();
    }
    const float fill[3] = {c.texel[0], c.texel[1], c.space};
    draw(st.light, kFill, kClose, fill);
    cut();
  }
  const bool rays = look.rays > 0 && s.sun > 0 && depth;
  if (rays) {
    struct {
      float sun[2], unproject[2], reach, sky, aspect, second;
    } c{{s.sun_x, s.sun_y}, {unproject[0], unproject[1]}, 0.25f + 0.75f * look.rays_length, s.far_plane, wide / high, 0};
    draw(st.rays[0], kRays, world ? kRaysFog : kRaysPicture, c);
    c.second = 1;
    draw(st.rays[1], kRays, kRaysSoft, c);
    cut();
  } else {
    idle(st.rays[1]);
  }
  const bool glow = look.bloom > 0 || look.halation > 0 || look.clarity != 0, reaching = look.bloom > 0 && look.bloom_size > 0;
  if (glow) {
    struct {
      float texel[2], along[2], tint[4], from[2];
    } c{{1 / wide, 1 / high}, {0, 0}, {std::exp2(look.bloom_warmth * 0.7f), 1, std::exp2(-look.bloom_warmth * 1.1f), lens ? 0.f : 1.f}, {0.35f * std::exp2(look.bloom_from * 2), 2.2f * std::exp2(look.bloom_from * 1.4f)}};
    // A large picture is read with wider steps, so that nothing falls between them.
    c.texel[0] *= wide / st.glows[0].size.width / 4, c.texel[1] *= high / st.glows[0].size.height / 4;
    const auto blur = [&](const Picture (&p)[2], Set across, Set down) {
      c = {{1.f / p[0].size.width, 1.f / p[0].size.height}, {1, 0}, {1, 1, 1, 0}, {0, 0}};
      draw(p[1], kGlow, across, c);
      c.along[0] = 0, c.along[1] = 1;
      draw(p[0], kGlow, down, c);
    };
    draw(st.glows[0], kGlow, lens ? kGlowLens : world ? kGlowFog : kGlowPicture, c);
    blur(st.glows, kGlowAcross, kGlowDown);
    if (reaching) {
      c = {{1.f / st.glows[0].size.width, 1.f / st.glows[0].size.height}, {0, 0}, {1, 1, 1, 0}, {0, 0}};
      draw(st.wides[0], kGlow, kWideFrom, c);
      blur(st.wides, kWideAcross, kWideDown);
    }
  } else {
    idle(st.glows[0]);
  }
  if (!reaching) idle(st.wides[0]);
  cut();
  struct {
    float balance[4], lift[4], gamma[4], gain[4], bloom, seed, bars, shoulder;
    std::uint32_t vignette, grain, clear, glows, tones, lens, more;
    float scale;
  } c{};
  const float light = std::exp2(look.exposure);
  c.balance[0] = light * std::exp2(look.temperature * 0.45f + look.tint * 0.12f);
  c.balance[1] = light * std::exp2(-look.tint * 0.35f);
  c.balance[2] = light * std::exp2(-look.temperature * 0.6f + look.tint * 0.12f);
  c.balance[3] = lens ? 0.f : 1.f;
  for (int i = 0; i < 3; ++i) {
    c.lift[i] = (look.lift[i] + look.lift[3]) * 0.3f;
    c.gamma[i] = std::exp2(look.gamma[i] + look.gamma[3]) - 1;
    c.gain[i] = (look.gain[i] + look.gain[3]) * 0.6f;
  }
  c.lift[3] = look.contrast * (look.contrast > 0 ? 1.2f : 0.9f);
  c.gamma[3] = look.saturation * (look.saturation > 0 ? 1.5f : 1.f);
  c.gain[3] = g_table_size && !look.lut.empty() ? look.lut_amount : 0;
  c.bloom = look.bloom * 0.7f * (1 - 0.6f * look.bloom_size);
  c.seed = s.seed;
  c.bars = look.bars;
  const float shine = rays ? look.rays * s.sun * 0.3f : 0;
  c.vignette = Pair(look.vignette, look.vignette_size), c.grain = Pair(look.grain, look.grain_size), c.clear = Pair(s.crisp, s.clean), c.glows = Pair(look.bloom_size, look.halation);
  c.tones = Pair(look.vibrance, look.split), c.lens = Pair(look.fringe, look.bend), c.more = Pair(look.clarity, shine);
  c.scale = larger;
  // What white becomes. Above 1 the bright parts are bent, so that this is the new white.
  c.shoulder = std::pow((1 + look.bloom * 0.7f) * std::max({c.balance[0], c.balance[1], c.balance[2]}), 1 / 2.2f) * (1 + std::max({c.gain[0], c.gain[1], c.gain[2]}));
  Fill(commands, pass, frame, on.size, g_draws[&st == &g_file ? kGradeFile : kGrade], st.sets[lens ? kGradeLens : world ? kGradeFog : kGradePicture], c);
}

Settings Asked(std::shared_ptr<const Lut>& lut, bool& new_lut) {
  std::lock_guard lock(g_asking);
  lut = g_asked_lut;
  new_lut = !g_broken && std::exchange(g_new_lut, false);
  return g_asked;
}
}  // namespace

bool Record(const Target& on, VkCommandBuffer commands, VkImage image, VkFramebuffer frame) {
  {
    std::lock_guard lock(g_depth_lock);
    if (g_biggest) g_needed = std::exchange(g_biggest, 0);
#ifdef DOLLY_DEV
    g_seen_before = std::exchange(g_seen, {});
    g_nth = 0;
#endif
  }
  if (!Wanted()) return false;
  std::shared_ptr<const Lut> lut;
  bool new_lut;
  const Settings s = Asked(lut, new_lut);
  if (!s.active) {  // changed just now
    std::lock_guard lock(g_asking);
    g_new_lut = g_new_lut || new_lut;
    return false;
  }
  g_on = on;
  if (!Ready(on, lut, new_lut, g_window)) return g_broken = true, false;
  Paint(on, g_window, s, commands, image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, on.pass, frame, image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  return true;
}

// The same picture as on the window, as large as the game draws it.
VkImage RecordBig(const Target& on, VkCommandBuffer& commands, VkExtent2D& size, const Next& next) {
  if (g_broken) return VK_NULL_HANDLE;
  g_on = on;
  g_big_used = g_presents;
  VkImage from;
  {
    std::lock_guard lock(g_depth_lock);
    if (!g_big_wanted.width) return VK_NULL_HANDLE;
    if (!g_big.image || g_big.size.width != g_big_wanted.width || g_big.size.height != g_big_wanted.height) {
      if (g_big.image) g_old.push_back({g_big, g_presents + 30});
      g_big = {};
      g_big_copies = g_big_since = 0;
      if (!Make(g_big, on.format, g_big_wanted, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) Free(g_big);
      return VK_NULL_HANDLE;
    }
    // Recorded is not drawn yet.
    if (g_big_copies && !g_big_since) g_big_since = g_presents;
    if (!g_big_since || g_presents < g_big_since + 4) return VK_NULL_HANDLE;
    from = g_big.image, size = g_big.size;
  }
  Target large = on;
  large.size = size;
  // The window's picture may be drawn with the table on hand already, so another one waits for the next picture.
  Settings s;
  std::shared_ptr<const Lut> lut;
  {
    std::lock_guard lock(g_asking);
    s = g_asked, lut = g_asked_lut;
    if (!g_table.image) g_new_lut = false;
  }
  // Without room for it the file gets the window's picture.
  if (!Ready(large, lut, false, g_file)) {
    if (!g_draws[kGradeFile]) g_broken = true;  // not the pictures but what draws them, and trying again would lose the first half
    for (Picture* p : g_file.All()) Free(*p);
    return VK_NULL_HANDLE;
  }
  Paint(large, g_file, s, commands, from, kSource, g_file_pass, g_file.out.frame, g_file.out.image, kSource, &next);
  return g_file.out.image;
}

// Counts the pictures, and gives the room for large ones back when no file is made any more.
void Tend(VkQueue queue) {
  ++g_presents;
  std::erase_if(g_old, [](Old& o) { return o.until <= g_presents ? Free(o.picture), true : false; });
  if (g_big_on || !g_on.device || g_presents < g_big_used + 60) return;
  if (g_file.copy.image) {
    vk.vkQueueWaitIdle(queue);
    for (Picture* p : g_file.All()) Free(*p);
  }
  std::lock_guard lock(g_depth_lock);
  if (g_big.image) g_old.push_back({g_big, g_presents + 30});
  g_big = {};
  g_big_wanted = {};
  g_big_copies = g_big_since = 0;
}

void DropSized() {
  if (!g_on.device) return;
  for (Stage* st : {&g_window, &g_file})
    for (Picture* p : st->All()) Free(*p);
}

void Drop(bool idle) {
  if (!g_on.device) return;
  DropSized();
  // The game may still have work with these on its way. Then the depth pictures stay behind.
  if (idle) {
    for (Old& o : g_old) Free(o.picture);
    std::lock_guard lock(g_depth_lock);
    Free(g_depth);
    Free(g_big);
  }
  g_old.clear();
  Free(g_table);
  if (g_upload) vk.vkDestroyBuffer(g_on.device, g_upload, nullptr);
  if (g_upload_memory) vk.vkFreeMemory(g_on.device, g_upload_memory, nullptr);
  for (VkPipeline p : g_draws)
    if (p) vk.vkDestroyPipeline(g_on.device, p, nullptr);
  for (VkRenderPass p : {g_pass, g_more_pass, g_file_pass})
    if (p) vk.vkDestroyRenderPass(g_on.device, p, nullptr);
  if (g_shape) vk.vkDestroyPipelineLayout(g_on.device, g_shape, nullptr);
  if (g_pool) vk.vkDestroyDescriptorPool(g_on.device, g_pool, nullptr);
  if (g_layout) vk.vkDestroyDescriptorSetLayout(g_on.device, g_layout, nullptr);
  for (VkSampler s : {g_smooth, g_exact})
    if (s) vk.vkDestroySampler(g_on.device, s, nullptr);
  g_on = {};
}
#ifdef DOLLY_DEV
std::string DepthsSeen(int only) {
  std::lock_guard lock(g_depth_lock);
  if (only == -2) {
    std::string out = "\n";
    for (auto& [text, count] : g_samplers) out += std::to_string(count) + " x " + text;
    return out;
  }
  g_only = only;
  return g_seen_before;
}
bool DepthPicture(VkImage& image, VkExtent2D& size) {
  std::lock_guard lock(g_depth_lock);
  image = g_depth.image, size = g_depth.size;
  return g_depth_since != 0;
}
#endif
}  // namespace dolly::effects
