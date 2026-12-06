#include "ICameraTransition.h"

int* __thiscall ICameraTransition::Cut()
{
	return Hook::CallClassMethod<int*, ICameraTransition*>(0x004664B0, this);
}