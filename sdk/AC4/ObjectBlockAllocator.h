#pragma once

#include "Global.h"

namespace ObjectBlockAllocator
{
	int __fastcall CreateObject(int classHash, uint64_t fileID, int memoryOffset);
}
