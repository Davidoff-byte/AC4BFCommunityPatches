#pragma once

#include <Windows.h>
#include <iostream>

// Forwards to the module's log (cp::Api->Log with the calling module), there is no log file or console
namespace Log
{
	void __cdecl WriteLog(const char* str, ...);
	void __cdecl WriteLogRaw(const char* str, ...);
	void __cdecl WriteLog(const wchar_t* str, ...);
	void __cdecl WriteLogRaw(const wchar_t* str, ...);
}
