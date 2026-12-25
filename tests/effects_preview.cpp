// effects_preview <window.raw> <large.raw> <depth.raw> <out folder> [scene ...]: draws Dolly's effects on a picture kept from the game,
// without the game. The pictures are BGRA, 1920 x 1080 and 3840 x 2160; the depth has a float for each pixel of the large one.
// VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation makes it a test of how Vulkan is used as well.
#include "../src/plugin/effects.cpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <string>

namespace dolly::shadows {
void Barrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, std::uint32_t, const VkImageMemoryBarrier*) {}
bool Begin(VkCommandBuffer, const VkRenderPassBeginInfo*, VkSubpassContents) { return false; }
}  // namespace dolly::shadows

using namespace dolly;
using namespace dolly::effects;
static int g_complaints = 0;
static VkBool32 VKAPI_CALL Complain(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* d, void*) {
  if (++g_complaints <= 12) std::printf("VULKAN: %.700s\n", d->pMessage);
  return VK_FALSE;
}
static std::vector<char> Read(const char* file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
struct Memory_ {
  VkBuffer buffer;
  VkDeviceMemory memory;
  void* at;
};

int main(int argc, char** argv) {
  if (argc < 5) return 2;
  LoadLibraryW(L"vulkan-1.dll");
  vk.Bind();
#define GET(f) const auto f = reinterpret_cast<PFN_##f>(LoadVulkan(#f))
  GET(vkCreateInstance); GET(vkEnumeratePhysicalDevices); GET(vkCreateDevice); GET(vkGetDeviceQueue); GET(vkGetInstanceProcAddr); GET(vkGetPhysicalDeviceProperties); GET(vkCreateQueryPool); GET(vkCmdResetQueryPool);
  GET(vkCmdWriteTimestamp); GET(vkGetQueryPoolResults); GET(vkDestroyDevice); GET(vkDestroyInstance); GET(vkDestroyQueryPool);
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.apiVersion = VK_API_VERSION_1_2;
  const char* debug = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
  const bool strict = GetEnvironmentVariableW(L"VK_INSTANCE_LAYERS", nullptr, 0) != 0;
  VkInstanceCreateInfo ic{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ic.pApplicationInfo = &app;
  const char* instance_extensions[] = {"VK_KHR_surface", debug};
  ic.enabledExtensionCount = strict ? 2 : 1, ic.ppEnabledExtensionNames = instance_extensions;
  VkInstance instance;
  if (!Ok(vkCreateInstance(&ic, nullptr, &instance))) return std::printf("no instance\n"), 1;
  VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
  if (strict) {
    VkDebugUtilsMessengerCreateInfoEXT m{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    m.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
    m.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT;
    m.pfnUserCallback = Complain;
    reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"))(instance, &m, nullptr, &messenger);
  }
  std::uint32_t one = 1;
  VkPhysicalDevice gpu;
  vkEnumeratePhysicalDevices(instance, &one, &gpu);
  VkPhysicalDeviceProperties about;
  vkGetPhysicalDeviceProperties(gpu, &about);
  const float priority = 1;
  const VkDeviceQueueCreateInfo qc{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, 0, 1, &priority};
  VkDeviceCreateInfo dc{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  const char* swapchain = "VK_KHR_swapchain";
  dc.queueCreateInfoCount = 1, dc.pQueueCreateInfos = &qc, dc.enabledExtensionCount = 1, dc.ppEnabledExtensionNames = &swapchain;
  VkDevice device;
  if (!Ok(vkCreateDevice(gpu, &dc, nullptr, &device))) return std::printf("no device\n"), 1;
  VkQueue queue;
  vkGetDeviceQueue(device, 0, 0, &queue);
  g_on.gpu = gpu, g_on.device = device;
  g_barrier.original = vk.vkCmdPipelineBarrier, g_blit.original = vk.vkCmdBlitImage;

  constexpr VkFormat kShownAs = VK_FORMAT_B8G8R8A8_UNORM;
  const VkExtent2D window{1920, 1080}, large{3840, 2160};
  // As the overlay makes it.
  const VkAttachmentDescription a{0, kShownAs, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_LOAD, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
  const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription sub{};
  sub.colorAttachmentCount = 1, sub.pColorAttachments = &ref;
  constexpr VkPipelineStageFlags kDraw = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  constexpr VkAccessFlags kAccess = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  const VkSubpassDependency order[2] = {{VK_SUBPASS_EXTERNAL, 0, kDraw, kDraw, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, kAccess, 0}, {0, VK_SUBPASS_EXTERNAL, kDraw, kDraw | VK_PIPELINE_STAGE_TRANSFER_BIT, kAccess, kAccess | VK_ACCESS_TRANSFER_READ_BIT, 0}};
  VkRenderPassCreateInfo pc{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  pc.attachmentCount = pc.subpassCount = 1, pc.pAttachments = &a, pc.pSubpasses = &sub, pc.dependencyCount = 2, pc.pDependencies = order;
  VkRenderPass pass;
  vk.vkCreateRenderPass(device, &pc, nullptr, &pass);

  Picture shown, source, depth;
  if (!Make(shown, kShownAs, window, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0, pass) ||
      !Make(source, kShownAs, large, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) || !Make(depth, VK_FORMAT_R32_SFLOAT, large, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT))
    return std::printf("no pictures\n"), 1;
  const auto room = [&](std::size_t bytes) {
    Memory_ r{};
    VkBufferCreateInfo b{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    b.size = bytes, b.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    vk.vkCreateBuffer(device, &b, nullptr, &r.buffer);
    VkMemoryRequirements need;
    vk.vkGetBufferMemoryRequirements(device, r.buffer, &need);
    Memory(need, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, r.memory);
    vk.vkBindBufferMemory(device, r.buffer, r.memory, 0);
    vk.vkMapMemory(device, r.memory, 0, VK_WHOLE_SIZE, 0, &r.at);
    return r;
  };
  const std::size_t small_bytes = 1920 * 1080 * 4, large_bytes = 4 * small_bytes;
  Memory_ in = room(small_bytes + 2 * large_bytes), out = room(small_bytes + large_bytes);
  {
    std::size_t to = 0;
    for (int i = 1; i <= 3; ++i) {
      const auto bytes = Read(argv[i]);
      if (bytes.size() != (i == 1 ? small_bytes : large_bytes)) return std::printf("%s has the wrong size\n", argv[i]), 1;
      std::memcpy(static_cast<char*>(in.at) + to, bytes.data(), bytes.size());
      to += bytes.size();
    }
  }
  VkCommandPoolCreateInfo cp{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, nullptr, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, 0};
  VkCommandPool pool;
  vk.vkCreateCommandPool(device, &cp, nullptr, &pool);
  const VkCommandBufferAllocateInfo ca{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, nullptr, pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1};
  VkCommandBuffer commands;
  vk.vkAllocateCommandBuffers(device, &ca, &commands);
  VkCommandBuffer pieces[64];
  VkCommandBufferAllocateInfo cb = ca;
  cb.commandBufferCount = 64;
  vk.vkAllocateCommandBuffers(device, &cb, pieces);
  VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
  qi.queryType = VK_QUERY_TYPE_TIMESTAMP, qi.queryCount = 3;
  VkQueryPool times;
  vkCreateQueryPool(device, &qi, nullptr, &times);

  SetScreen(1920, 1080);
  Settings usual;
  usual.active = true;
  usual.fov = 81, usual.near_plane = 0.1f, usual.far_plane = 208, usual.distance = 3.3f, usual.seed = 0.41f;
  usual.sun = 1, usual.sun_x = 0.52f, usual.sun_y = 0.12f;
  struct Scene {
    const char* name;
    std::function<void(Settings&)> change;
  };
  const Scene scenes[] = {
      {"plain", [](Settings&) {}}, {"smooth", [](Settings& s) { s.smooth = true; }}, {"clean", [](Settings& s) { s.clean = 1; }}, {"crisp", [](Settings& s) { s.crisp = 1; }},
      {"shade", [](Settings& s) { s.shaded = 1; }}, {"bounce", [](Settings& s) { s.bounce = 1; }}, {"focus", [](Settings& s) { s.focus = true; }}, {"fog", [](Settings& s) { s.fog = true, s.look.world.fog_distance = 40; }},
      {"glow", [](Settings& s) { s.look.bloom = 0.6f; }}, {"glowfar", [](Settings& s) { s.look.bloom = 0.6f, s.look.bloom_size = 1; }}, {"glowwarm", [](Settings& s) { s.look.bloom = 0.6f, s.look.bloom_warmth = 1, s.look.bloom_from = -1; }},
      {"halation", [](Settings& s) { s.look.halation = 1; }}, {"rays", [](Settings& s) { s.look.rays = 0.6f; }}, {"clarity", [](Settings& s) { s.look.clarity = 1; }}, {"soft", [](Settings& s) { s.look.clarity = -1; }},
      {"vibrance", [](Settings& s) { s.look.vibrance = 1; }}, {"split", [](Settings& s) { s.look.split = 1; }}, {"splitback", [](Settings& s) { s.look.split = -1; }}, {"fringe", [](Settings& s) { s.look.fringe = 1; }},
      {"bend", [](Settings& s) { s.look.bend = 1; }}, {"pinch", [](Settings& s) { s.look.bend = -1; }}, {"grain", [](Settings& s) { s.look.grain = 1, s.look.grain_size = 1; }}, {"vignette", [](Settings& s) { s.look.vignette = 1, s.look.vignette_size = -1; }},
      {"all", [](Settings& s) { s.smooth = s.focus = s.fog = true, s.clean = s.crisp = 0.8f, s.shaded = 1, s.bounce = 0.5f, s.look.bloom = 0.3f, s.look.bloom_size = 0.6f, s.look.rays = 0.5f, s.look.clarity = 0.4f, s.look.fringe = 0.3f, s.look.halation = 0.3f, s.look.bars = 2.39f; }},
      {"off", [](Settings& s) { s = {}; }}};
  int drawn = 0;
  for (const Scene& scene : scenes) {
    bool asked = argc == 5;
    for (int i = 5; i < argc; ++i) asked = asked || !std::strcmp(argv[i], scene.name);
    if (!asked) continue;
    Settings s = usual;
    scene.change(s);
    effects::Set(s);
    KeepBig(true);
    double window_ms = 0, large_ms = 0, longest = 0;
    int count = 0;
    bool got_large = false;
    for (int turn = 0; turn < (drawn ? 6 : 14); ++turn) {
      Tend(queue);
      VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
      vk.vkResetCommandBuffer(commands, 0);
      vk.vkBeginCommandBuffer(commands, &begin);
      vkCmdResetQueryPool(commands, times, 0, 3);
      // What the game does: its picture and its depth, read back into the layouts they have there.
      const auto fill = [&](const Picture& p, std::size_t offset, VkImageLayout after) {
        VkImageMemoryBarrier b = Turn(p.image, VK_IMAGE_LAYOUT_UNDEFINED, kDest, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
        vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy c{};
        c.bufferOffset = offset, c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, c.imageExtent = {p.size.width, p.size.height, 1};
        vk.vkCmdCopyBufferToImage(commands, in.buffer, p.image, kDest, 1, &c);
        b = Turn(p.image, kDest, after, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
        vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
      };
      fill(shown, 0, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR), fill(source, small_bytes, kSource), fill(depth, small_bytes + large_bytes, kRead);
      if (g_copying) CopyDepth(commands, depth.image, large);
      VkImageBlit part{};
      part.srcSubresource = part.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      part.srcOffsets[1] = {3840, 2160, 1}, part.dstOffsets[1] = {1920, 1080, 1};
      CopyBig(commands, source.image, kSource, part, large);
      const Target target{gpu, device, queue, kShownAs, window, pass};
      vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, times, 0);
      if (Wanted()) Record(target, commands, shown.image, shown.frame);
      vkCmdWriteTimestamp(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, times, 1);
      // Each piece is waited for, so that its time is known. The game does not do that.
      const auto send = [&](VkCommandBuffer c) {
        vk.vkEndCommandBuffer(c);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1, submit.pCommandBuffers = &c;
        const auto from = std::chrono::steady_clock::now();
        if (!Ok(vk.vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE)) || !Ok(vk.vkQueueWaitIdle(queue))) std::printf("%s: THE CARD FAILED\n", scene.name), std::exit(1);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
      };
      vk.vkBeginCommandBuffer(pieces[0], &begin);
      send(commands);
      count = 1, large_ms = longest = 0;
      const Next next = [&](VkCommandBuffer done) {
        const double ms = send(done);
        large_ms += ms, longest = std::max(longest, ms);
        vk.vkBeginCommandBuffer(pieces[count], &begin);
        return pieces[count++];
      };
      VkCommandBuffer last = pieces[0];
      VkExtent2D size{};
      const VkImage file = RecordBig(target, last, size, next);
      const double end = send(last);
      large_ms += end, longest = std::max(longest, end);
      vk.vkResetCommandBuffer(commands, 0);
      vk.vkBeginCommandBuffer(commands, &begin);
      got_large = file != VK_NULL_HANDLE;
      const auto take = [&](VkImage image, VkImageLayout layout, VkExtent2D e, std::size_t offset) {
        VkImageMemoryBarrier b = Turn(image, layout, kSource, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        vk.vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy c{};
        c.bufferOffset = offset, c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, c.imageExtent = {e.width, e.height, 1};
        vk.vkCmdCopyImageToBuffer(commands, image, kSource, out.buffer, 1, &c);
      };
      take(shown.image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, window, 0);
      if (file) take(file, kSource, size, small_bytes);
      vk.vkEndCommandBuffer(commands);
      VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
      submit.commandBufferCount = 1, submit.pCommandBuffers = &commands;
      if (!Ok(vk.vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE)) || !Ok(vk.vkQueueWaitIdle(queue))) return std::printf("%s: THE CARD FAILED\n", scene.name), 1;
      std::uint64_t t[2] = {};
      vkGetQueryPoolResults(device, times, 0, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT);
      window_ms = (t[1] - t[0]) * about.limits.timestampPeriod / 1e6;
    }
    ++drawn;
    std::printf("%-10s window %5.2f ms, file %6.2f ms in %2d pieces, the longest %5.2f ms%s\n", scene.name, window_ms, large_ms, count, longest, got_large ? "" : "  NO LARGE PICTURE");
    const std::string to = std::string(argv[4]) + "/" + scene.name;
    std::ofstream(to + ".window.raw", std::ios::binary).write(static_cast<char*>(out.at), small_bytes);
    if (got_large) std::ofstream(to + ".large.raw", std::ios::binary).write(static_cast<char*>(out.at) + small_bytes, large_bytes);
  }
  // Another size, and then nothing at all any more.
  KeepBig(false);
  for (int i = 0; i < 100; ++i) Tend(queue);
  if (g_file.copy.image || g_big.image || !g_old.empty()) std::printf("large pictures were not given back\n"), ++g_complaints;
  effects::Drop(true);
  g_on.gpu = gpu, g_on.device = device;
  for (Picture* p : {&shown, &source, &depth}) Free(*p);
  for (Memory_* m : {&in, &out}) vk.vkDestroyBuffer(device, m->buffer, nullptr), vk.vkFreeMemory(device, m->memory, nullptr);
  vkDestroyQueryPool(device, times, nullptr);
  vk.vkDestroyCommandPool(device, pool, nullptr);
  vk.vkDestroyRenderPass(device, pass, nullptr);
  vkDestroyDevice(device, nullptr);
  if (messenger) reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"))(instance, messenger, nullptr);
  vkDestroyInstance(instance, nullptr);
  std::printf("%d complaints\n", g_complaints);
  return g_complaints != 0;
}
