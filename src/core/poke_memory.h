#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace PokeMemory {
constexpr VAddr LINEAR_HEAP_VADDR = 0x30000000u;
constexpr VAddr LINEAR_HEAP_VADDR_END = 0x40000000u;
constexpr VAddr NEW_LINEAR_HEAP_VADDR = 0x20000000u;
constexpr VAddr NEW_LINEAR_HEAP_VADDR_END = 0x28000000u;

bool SearchMemoryValue(uint16_t value, const std::string& description);
static std::vector<VAddr> SearchMemoryForValue(uint16_t target_value, const std::string& value_name);
bool ReadCurrentHPValuesOnly(const std::string& description);
static void ReadCurrentHPValues();
void DisplayCurrentHPValues();
void LogBattleMemoryBetweenSlots();
void LogMemoryToFile(VAddr direccion, int size);

} // namespace PokeMemory
