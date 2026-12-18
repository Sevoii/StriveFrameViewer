#pragma once
#include <string>
#define STR(x) L##x
namespace RC { enum class LogLevelE { Verbose, Warning }; namespace LogLevel { constexpr auto Verbose = LogLevelE::Verbose; constexpr auto Warning = LogLevelE::Warning; }
namespace Output { template <LogLevelE L, class... A> void send(const wchar_t*, A&&...) {} } }
