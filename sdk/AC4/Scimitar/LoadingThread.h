#pragma once

#include "../Global.h"
#include "../HandleManager.h"

class LoadingThread
{
public:
	void* vftable;
	int unk00;
	int unk01;
	int threadID;
	int unk02;

	inline static LoadingThread* GetInstance()
	{
		return *(LoadingThread**)0x04DD98E0;
	}

	static char __fastcall AddLoadTask(int a1_can_be_0, int FastLoadDataStream, int a3_const_FFFFFFFF, uint64_t ID, int InvalidHandle, int a7_can_be_0, int a8_can_be_0, int a9_can_be_0, int a10_can_be_0, char a11_can_be_0);
	static int __fastcall GetWaitTasks();
	static bool __fastcall IsLoading();
	static int __fastcall GetLoadTaskCount();
	static int __fastcall LoadFile(uint64_t ID, bool forceReload);
	static bool __fastcall IsFileInMountedForges(uint64_t ID);
	static void* __fastcall DeleteHandleObject(int* handle);
	static void* __fastcall DeleteObject(int* object);
};
