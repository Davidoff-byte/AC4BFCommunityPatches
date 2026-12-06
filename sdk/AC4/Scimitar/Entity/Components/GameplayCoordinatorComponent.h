#pragma once

#include "..\..\..\Global.h"
#include "..\Entity.h"
#include "Component.h"

class GameplayCoordinatorComponent : Component
{
public:
	Entity* Owner;
	int* ActionKitHandle;

public:
	inline static ClassDescriptor* GetStaticClassDescriptor()
	{
		return Hook::CallCdeclMethod<ClassDescriptor*>(0x0079B5E0);
	}

	int HandleTrigger(int trigger, int a3);

	inline int SetEnabled(bool enabled)
	{
		return Component::SetEnabled(enabled);
	}

	inline bool GetEnabled()
	{
		return (m_ObjectFlags & 0x4000000) != 0;
	}
};
