#pragma once
// The controller belongs to the skater. Dolly only takes it away while a take plays, so the hidden live skater stays put.
namespace dolly::input {
bool Install();
void Remove();
void KeepFromGame(bool keep);
}  // namespace dolly::input
