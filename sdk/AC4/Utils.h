#pragma once

#include "Global.h"

namespace Utils
{
	void __stdcall GetDesktopResolution(int& horizontal, int& vertical);
	void __stdcall GetWindowSize(HWND hwnd, int& width, int& height);
}