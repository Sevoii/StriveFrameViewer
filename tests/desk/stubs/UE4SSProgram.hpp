#pragma once
#include <string>
namespace RC { struct UE4SSProgram { static UE4SSProgram& get_program() { static UE4SSProgram p; return p; } std::wstring get_working_directory() { return L"."; } }; }
#include <ctime>
inline int localtime_s(std::tm* t, const std::time_t* tt) { localtime_r(tt, t); return 0; }
