#pragma once

#include "Global.h"
#include "Time.h"
#include "Log.h"

class ObjectManager
{
public:
	static ObjectManager* GetInstance()
	{
		return (ObjectManager*)0x04DD9824;
	}

	static void* CreateObject(uint32_t hash)
	{
		return Hook::CallStdMethod<void*, uint32_t, void*>(0xA1D0E0, hash, 0);
	}

	void* GetPtrForID(uint64_t ID);
};
