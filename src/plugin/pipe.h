#pragma once
// A local command line into the running game: one text line in, one text reply out.
#include <functional>
#include <string>

namespace dolly::pipe {
using Handler = std::function<std::string(const std::string&)>;
void Start(Handler handler);
}  // namespace dolly::pipe
