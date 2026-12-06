#include "Log.h"
#include <Windows.h>
#include <cstdio>
#include <mutex>

namespace Log
{
	namespace
	{
		std::mutex Mutex;
		FILE* File = nullptr;

		const char* LevelNames[] = { "", "WARNING: ", "ERROR: " };
	}

	void Open(const std::filesystem::path& path)
	{
		std::lock_guard lock(Mutex);

		File = _wfsopen(path.c_str(), L"w", _SH_DENYWR);
	}

	void WriteV(const char* owner, CP_LogLevel level, const char* format, va_list args)
	{
		char message[2048];
		vsnprintf(message, sizeof(message), format, args);

		SYSTEMTIME time;
		GetLocalTime(&time);

		char line[2304];
		snprintf(line, sizeof(line), "[%02u:%02u:%02u.%03u] [%s] %s%s\n", time.wHour, time.wMinute, time.wSecond, time.wMilliseconds, owner, LevelNames[level <= CP_LOG_ERROR ? level : CP_LOG_ERROR], message);

		std::lock_guard lock(Mutex);

		OutputDebugStringA(line);

		if (File)
		{
			fputs(line, File);
			fflush(File);
		}
	}

	void Write(const char* owner, CP_LogLevel level, const char* format, ...)
	{
		va_list args;
		va_start(args, format);
		WriteV(owner, level, format, args);
		va_end(args);
	}
}
