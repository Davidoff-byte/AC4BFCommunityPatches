#pragma once

#include "Global.h"
#include "DebugTask.h"

class CLAssassin
{
private:
	int* vtable;
	int flags;
	char padding_00000[0x52];

public:
	int* AssassinTask;
	DebugTask* DebugTask;
};