#pragma once

#include "Global.h"

class UIInventoryContext : ManagedObject
{
public:
	inline static UIInventoryContext* __fastcall FindContext()
	{
		return (UIInventoryContext*)Hook::CallStdMethod<int>(0x01B19210);
	}

	int __fastcall Find(int category);
};