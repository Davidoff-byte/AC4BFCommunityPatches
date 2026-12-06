#include "ObjectManager.h"

void* ObjectManager::GetPtrForID(uint64_t ID)
{
	return Hook::CallClassMethod<void*, ObjectManager*, uint64_t>(0x00A1F160, this, ID);
}

