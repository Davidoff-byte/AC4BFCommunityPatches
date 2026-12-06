#pragma once

#include <Windows.h>
#include <iostream>

namespace Time
{
	extern char* currtime;
	char* __fastcall convtime(const struct tm* timeptr);
	char* __stdcall GetTime();
	wchar_t* __stdcall GetDate();
	wchar_t* __stdcall GetTimeW();
}