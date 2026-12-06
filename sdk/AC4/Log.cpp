#include "Log.h"

#include <CommunityPatches/Module.h>
#include <cstdarg>
#include <cstdio>

namespace Log
{
	namespace
	{
		void Write(const char* buffer)
		{
			if (cp::Api)
			{
				cp::Api->Log(cp::Self, CP_LOG_INFO, "%s", buffer);
			}
		}

		void WriteWide(const wchar_t* format, va_list args)
		{
			wchar_t wide[2048];
			_vsnwprintf_s(wide, _TRUNCATE, format, args);

			char buffer[4096];

			if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, buffer, sizeof(buffer), nullptr, nullptr) == 0)
			{
				buffer[0] = '\0';
			}

			Write(buffer);
		}
	}

	void __cdecl WriteLog(const char* str, ...)
	{
		char buffer[2048];

		va_list args;
		va_start(args, str);
		vsnprintf_s(buffer, _TRUNCATE, str, args);
		va_end(args);

		Write(buffer);
	}

	// The module log is line based, so raw writes are logged as their own line too
	void __cdecl WriteLogRaw(const char* str, ...)
	{
		char buffer[2048];

		va_list args;
		va_start(args, str);
		vsnprintf_s(buffer, _TRUNCATE, str, args);
		va_end(args);

		Write(buffer);
	}

	void __cdecl WriteLog(const wchar_t* str, ...)
	{
		va_list args;
		va_start(args, str);
		WriteWide(str, args);
		va_end(args);
	}

	void __cdecl WriteLogRaw(const wchar_t* str, ...)
	{
		va_list args;
		va_start(args, str);
		WriteWide(str, args);
		va_end(args);
	}
}
