#include "SystemStateManager.h"

void __thiscall SystemStateManager::PauseEngine(bool pause)
{
	Hook::CallClassMethod<void, SystemStateManager*, bool>(0x0041AA70, this, pause);
}
