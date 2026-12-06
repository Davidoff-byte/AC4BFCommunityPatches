#pragma once

#include "..\..\..\Global.h"
#include "..\Entity.h"
#include "Component.h"

class ActionComponent : Component
{
public:
	Entity* Owner;
	int* ActionKitHandle;

public:
	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x00648BA0);
	}

	int __fastcall SetTargetAction(int actionAlias, int a3_seems_always_0, int ActionTransition, int a5_seems_always_0xFFFF, int ActionTransitionLayer);
	void SetActionKit(int* handle);

	inline int SetEnabled(bool enabled)
	{
		return Component::SetEnabled(enabled);
	}
};
