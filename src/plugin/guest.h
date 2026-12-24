#pragma once
// Access to the running title through the runtime's own exports. Nothing here patches code.
#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include "plugin/ppc.h"

namespace dolly::guest {
using Func = void (*)(PPCContext& ctx, std::uint8_t* base);
struct Command {
  std::string name;
  std::uint32_t handler;
};

bool Bind();              // Resolves the exports. False when one is missing.
void* CurrentThread();    // The calling thread's ThreadState, null on a thread the title does not own.
bool Attach(void* thread_state);
bool Attached();
Func Find(std::uint32_t address);

bool Read(std::uint32_t address, void* out, std::size_t size);  // false on unmapped memory
bool ReadU32(std::uint32_t address, std::uint32_t& out);
bool ReadFloat(std::uint32_t address, float& out);
bool Write(std::uint32_t address, const void* in, std::size_t size);
bool WriteU32(std::uint32_t address, std::uint32_t value);
bool WriteFloat(std::uint32_t address, float value);
bool ReadFloats(std::uint32_t address, float* out, int count);
bool WriteFloats(std::uint32_t address, const float* in, int count);
std::vector<Command> ScriptCommands();

// Calls a title function from inside a hook on the title's own thread. Every register is put back.
struct Result {
  std::uint32_t r3 = 0;
  double f1 = 0;
};
Result Call(PPCContext& ctx, std::uint32_t function, std::initializer_list<std::uint32_t> args, double f1 = 0);
}  // namespace dolly::guest
