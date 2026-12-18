#pragma once
#include <cstdint>
#include <string>
#include <cmath>
using std::sqrt;
namespace RC::Unreal { using uint64 = std::uint64_t; using uint32 = std::uint32_t; using uint8 = std::uint8_t; using int32 = std::int32_t;
class UFunction; class UObject { public: virtual ~UObject() = default; void ProcessEvent(UFunction*, void*) {} }; class UFunction : public UObject {}; class AActor : public UObject {}; 
class FString { public: FString(const wchar_t*) {} }; }
namespace Unreal = RC::Unreal;
