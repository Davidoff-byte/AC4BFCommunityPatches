#include "ActionComponent.h"

int __fastcall ActionComponent::SetTargetAction(int actionAlias, int a3_seems_always_0, int ActionTransition, int a5_seems_always_0xFFFF, int ActionTransitionLayer)
{
	return Hook::CallClassMethod<int, ActionComponent*, int, int, int, int, int>(0x006625D0, this, actionAlias, a3_seems_always_0, ActionTransition, a5_seems_always_0xFFFF, ActionTransitionLayer);
}

void ActionComponent::SetActionKit(int* handle)
{
	Hook::CallClassMethod<void, ActionComponent*, int*>(0x00671280, this, handle);
}