#include "Time.h"

namespace Time
{
	char* currtime = NULL;

	char* __fastcall convtime(const struct tm* timeptr)
	{
		static char result[9];
		sprintf_s(result, 9, "%.2d:%.2d:%.2d", timeptr->tm_hour, timeptr->tm_min, timeptr->tm_sec);
		return result;
	}

	wchar_t* __fastcall convtime_w(const struct tm* timeptr)
	{
		static wchar_t result[9];
		swprintf_s(result, 9, L"%.2d:%.2d:%.2d", timeptr->tm_hour, timeptr->tm_min, timeptr->tm_sec);
		return result;
	}

	wchar_t* __fastcall convdate(const struct tm* timeptr)
	{
		static wchar_t result[20];
		swprintf_s(result, 20, L"%.4d-%.2d-%.2d_%.2d-%.2d-%.2d", timeptr->tm_year + 1900, timeptr->tm_mon + 1, timeptr->tm_mday, timeptr->tm_hour, timeptr->tm_min, timeptr->tm_sec);
		return result;
	}

	char* __stdcall GetTime()
	{
		time_t rawtime;

		time(&rawtime);
		return convtime(localtime(&rawtime));
	}

	wchar_t* __stdcall GetTimeW()
	{
		time_t rawtime;

		time(&rawtime);
		return convtime_w(localtime(&rawtime));
	}

	wchar_t* __stdcall GetDate()
	{
		time_t rawtime;

		time(&rawtime);
		return convdate(localtime(&rawtime));
	}
}