#pragma once

#include "Global.h"

class ICameraTransition
{
private:
	char padding_0000[0x1F0];
public:
	int* Camera;
	int* __thiscall Cut();
};
