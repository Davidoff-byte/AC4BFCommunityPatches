#include "NavalManager.h"

void* __stdcall NavalManager::GetPlayerShip()
{
	return Hook::CallClassMethod<void*, NavalManager*>(0x0105B470, this);
}