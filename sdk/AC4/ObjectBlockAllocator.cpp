#include "ObjectBlockAllocator.h"

namespace ObjectBlockAllocator
{
	int __fastcall CreateObject(int classHash, uint64_t fileID, int memoryOffset)
	{
		// thiscall on the ObjectManager (0x04DD9824). The tweaker loaded ecx with inline asm before a stdcall call,
		// which only works as long as nothing in between touches ecx.
		return Hook::CallClassMethod<int, int, int, uint64_t, int>(0x00A201A0, 0x04DD9824, classHash, fileID, memoryOffset);
	}
}