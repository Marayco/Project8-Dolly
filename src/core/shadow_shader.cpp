#include "core/shadow_shader.h"

#include <cstring>
#include <initializer_list>
#include <map>
#include <string_view>

namespace dolly {
namespace {
enum Op : std::uint32_t {
  kName = 5, kExtension = 10, kMemoryModel = 14, kCapability = 17, kTypeBool = 20, kTypeInt = 21, kTypeFloat = 22, kTypeVector = 23, kTypeImage = 25, kTypePointer = 32, kConstant = 43, kFunction = 54,
  kVariable = 59, kLoad = 61, kAccessChain = 65, kInBoundsAccessChain = 66, kExtract = 81, kInsert = 82, kQuerySize = 103, kUToF = 112, kBitcast = 124, kIAdd = 128, kISub = 130, kAnd = 167, kSelect = 169,
  kEqual = 180, kBitInsert = 201, kBitExtract = 203, kLabel = 248,
};
using Words = std::vector<std::uint32_t>;
void Put(Words& out, Op op, std::initializer_list<std::uint32_t> rest) {
  out.push_back(static_cast<std::uint32_t>(rest.size() + 1) << 16 | op);
  out.insert(out.end(), rest);
}
std::string_view Text(const std::uint32_t* at, std::size_t words) {
  const char* s = reinterpret_cast<const char*>(at);
  return {s, strnlen(s, words * 4)};
}
}  // namespace

Words MeasureShadows(const std::uint32_t* code, std::size_t words) {
  if (words < 5 || code[0] != 0x07230203) return {};
  // ---- what there is
  std::uint32_t floats = 0, fetches = 0, pictures[2] = {}, type_int = 0, type_uint = 0, type_float = 0, type_bool = 0, type_float4 = 0, pointer_uint = 0;
  std::map<std::uint32_t, std::uint32_t> variable_type, points_to, constants, int_vectors;  // the last by length
  std::map<std::uint32_t, std::uint32_t> image_shape;                                      // 1: one of several layers, 0: a plain picture
  struct Chain {
    std::uint32_t base, index[3], count;
  };
  std::map<std::uint32_t, Chain> chains;
  std::size_t functions = 0, last_capability = 5;
  bool can_query = false;
  for (std::size_t i = 5; i < words;) {
    const std::uint32_t n = code[i] >> 16, op = code[i] & 0xFFFF;
    const std::uint32_t* a = code + i;
    if (!n || i + n > words) return {};
    if (op == kName && n > 2) {
      const std::string_view name = Text(a + 2, n - 2);
      if (name == "xe_uniform_float_constants") floats = a[1];
      else if (name == "xe_uniform_fetch_constants") fetches = a[1];
      else if (name == "xe_texture14_2d_u") pictures[0] = a[1];
      else if (name == "xe_texture15_2d_u") pictures[1] = a[1];
    } else if (op == kCapability) {
      last_capability = i + n;
      can_query |= a[1] == 50;
    } else if (op == kTypeBool) type_bool = a[1];
    else if (op == kTypeInt && a[2] == 32) (a[3] ? type_int : type_uint) = a[1];
    else if (op == kTypeFloat && a[2] == 32) type_float = a[1];
    else if (op == kTypeVector) {
      if (a[2] == type_float && a[3] == 4) type_float4 = a[1];
      if (a[2] == type_int) int_vectors[a[3]] = a[1];
    } else if (op == kTypeImage) image_shape[a[1]] = a[3] == 1 && a[6] == 0 ? a[5] : 9;
    else if (op == kTypePointer) {
      points_to[a[1]] = a[3];
      if (a[2] == 2 && a[3] == type_uint) pointer_uint = a[1];
    } else if (op == kConstant && n == 4) constants[a[2]] = a[3];
    else if (op == kFunction && !functions) functions = i;
    else if (op == kVariable && !functions) variable_type[a[2]] = a[1];
    else if ((op == kAccessChain || op == kInBoundsAccessChain) && n >= 6 && n <= 7) chains[a[2]] = {a[3], {a[4], a[5], n == 7 ? a[6] : 0}, n - 4};
    i += n;
  }
  if (!floats || !fetches || !pictures[0] || !pictures[1] || !type_int || !type_uint || !type_float || !type_bool || !type_float4 || !pointer_uint || !functions) return {};
  const std::uint32_t image = points_to[variable_type[pictures[0]]];
  if (!image || points_to[variable_type[pictures[1]]] != image || !image_shape.contains(image) || image_shape[image] > 1) return {};

  // ---- what is added before the functions
  std::uint32_t next = code[3];
  Words shared;
  const auto number = [&](std::uint32_t type, std::uint32_t v) { return Put(shared, kConstant, {type, next, v}), next++; };
  const std::uint32_t parts = image_shape[image] ? 3 : 2;
  std::uint32_t size_type = int_vectors.contains(parts) ? int_vectors[parts] : 0;
  if (!size_type) Put(shared, kTypeVector, {size_type = next++, type_int, parts});
  const std::uint32_t none = number(type_int, 0), one = number(type_uint, 1), zero = number(type_uint, 0), thirteen = number(type_uint, 13);
  // The word with the picture's size is the third of six; they are kept four and four.
  std::uint32_t row[2], column[2];
  for (int k = 0; k < 2; ++k) row[k] = number(type_int, ((14 + k) * 6 + 2) / 4), column[k] = number(type_int, ((14 + k) * 6 + 2) % 4);

  // ---- once, at the start of the shader: how large each picture is, and how large the game says it is
  Words start;
  std::uint32_t last[2], real[2], said[2];
  for (int k = 0; k < 2; ++k) {
    const std::uint32_t id = next;
    next += 10;
    Put(start, kLoad, {image, id, pictures[k]});
    Put(start, kQuerySize, {size_type, id + 1, id, none});
    Put(start, kExtract, {type_int, id + 2, id + 1, 0});
    Put(start, kBitcast, {type_uint, id + 3, id + 2});
    Put(start, kISub, {type_uint, last[k] = id + 4, id + 3, one});
    Put(start, kUToF, {type_float, real[k] = id + 5, id + 3});
    Put(start, kAccessChain, {pointer_uint, id + 6, fetches, none, row[k], column[k]});
    Put(start, kLoad, {type_uint, id + 7, id + 6});
    Put(start, kBitExtract, {type_uint, id + 8, id + 7, zero, thirteen});
    Put(start, kIAdd, {type_uint, id + 9, id + 8, one});
    Put(start, kUToF, {type_float, said[k] = next++, id + 9});
  }

  Words out(code, code + last_capability);
  out.reserve(words + 2048);
  if (!can_query) Put(out, kCapability, {50});
  out.insert(out.end(), code + last_capability, code + functions);
  out.insert(out.end(), shared.begin(), shared.end());
  bool started = false, labelled = false;
  int sizes = 0;
  for (std::size_t i = functions; i < words; i += code[i] >> 16) {
    const std::uint32_t n = code[i] >> 16, op = code[i] & 0xFFFF;
    const std::uint32_t* a = code + i;
    if (labelled && !started && op != kVariable) out.insert(out.end(), start.begin(), start.end()), started = true;
    if (op == kLabel) labelled = true;
    const auto from = op == kLoad ? chains.find(a[3]) : chains.end();
    int which = -1;
    if (from != chains.end() && from->second.base == fetches && from->second.count == 3 && a[1] == type_uint)
      if (const auto r = constants.find(from->second.index[1]), c = constants.find(from->second.index[2]); r != constants.end() && c != constants.end())
        for (int k = 0; k < 2; ++k)
          if (r->second * 4 + c->second == (14u + k) * 6 + 2) which = k;
    if (which >= 0) {
      const std::uint32_t id = next;
      next += 2;
      Put(out, kLoad, {a[1], id, a[3]});
      Put(out, kBitInsert, {type_uint, id + 1, id, last[which], zero, thirteen});
      Put(out, kBitInsert, {type_uint, a[2], id + 1, last[which], thirteen, thirteen});
      ++sizes;
    } else if (from != chains.end() && from->second.base == floats && a[1] == type_float4) {
      // One of these holds both sizes. It is known by its value.
      const std::uint32_t id = next;
      next += 9;
      Put(out, kLoad, {a[1], id, a[3]});
      Put(out, kExtract, {type_float, id + 1, id, 0});
      Put(out, kExtract, {type_float, id + 2, id, 1});
      Put(out, kEqual, {type_bool, id + 3, id + 1, said[0]});
      Put(out, kEqual, {type_bool, id + 4, id + 2, said[1]});
      Put(out, kAnd, {type_bool, id + 5, id + 3, id + 4});
      Put(out, kSelect, {type_float, id + 6, id + 5, real[0], id + 1});
      Put(out, kSelect, {type_float, id + 7, id + 5, real[1], id + 2});
      Put(out, kInsert, {type_float4, id + 8, id + 6, id, 0});
      Put(out, kInsert, {type_float4, a[2], id + 7, id + 8, 1});
    } else {
      out.insert(out.end(), a, a + n);
    }
  }
  if (!started || !sizes) return {};
  out[3] = next;
  return out;
}
}  // namespace dolly
