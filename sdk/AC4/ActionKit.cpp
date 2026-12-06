#include "ActionKit.h"

int ActionKit::AddDynamicActionBlock(int* handlePtr)
{
	return Hook::CallClassMethod<int, ActionKit*, int*>(0x004914D0, this, handlePtr);
}

int ActionKit::StopAllSecondaryActions(bool clearActions)
{
	return Hook::CallClassMethod<int, ActionKit*, bool>(0x00652080, this, clearActions);
}

ActionKit* ActionKit::Duplicate()
{
	return (ActionKit*)Hook::CallClassMethod<int*, ActionKit*, int, int>(0x0048EBE0, this, 0, 0);
}