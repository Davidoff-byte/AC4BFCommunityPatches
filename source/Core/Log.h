#pragma once

#include <CommunityPatches/API.h>
#include <cstdarg>
#include <filesystem>

namespace Log
{
	void Open(const std::filesystem::path& path);

	void WriteV(const char* owner, CP_LogLevel level, const char* format, va_list args);

	void Write(const char* owner, CP_LogLevel level, const char* format, ...);
}
