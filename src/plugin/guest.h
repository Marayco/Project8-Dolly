#pragma once
// Access to the running title through the runtime's own exports. Nothing here patches code.
#include <cstdint>
#include <string>
#include <vector>

struct PPCContext;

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
std::vector<Command> ScriptCommands();
}  // namespace dolly::guest
