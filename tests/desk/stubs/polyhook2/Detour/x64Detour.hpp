#pragma once
#include <cstdint>
namespace PLH { struct x64Detour { x64Detour(uint64_t, uint64_t, uint64_t*) {} bool hook() { return true; } }; }
