#include "LoadingThread.h"

char __fastcall LoadingThread::AddLoadTask(int Priority, int FastLoadDataStream, int a3_const_FFFFFFFF, uint64_t ID, int InvalidHandle, int a7_can_be_0, int a8_can_be_0, int a9_can_be_0, int mustReload, char a11_can_be_0)
{
	return Hook::CallCdeclMethod<char, int, int, int, uint64_t, int, int, int, int, int, char>(0x00A2A6C0, Priority, FastLoadDataStream, a3_const_FFFFFFFF, ID, InvalidHandle, a7_can_be_0, a8_can_be_0, a9_can_be_0, mustReload, a11_can_be_0);
}

int __fastcall LoadingThread::GetWaitTasks()
{
	return Hook::CallStdMethod<int>(0x00A278F0);
}

bool __fastcall LoadingThread::IsLoading()
{
	return Hook::CallStdMethod<bool>(0x00A26F70);
}

int __fastcall LoadingThread::GetLoadTaskCount()
{
	int* loadingThread = (int*)GetInstance();
	return loadingThread[108];
}

// DataDirectAccess::FindAlternateSourceForFile returns -1 when no mounted forge index contains the ID.
// AddLoadTask does not check that and crashes on the missing source, so LoadFile refuses such IDs.
// Note: the _patch forges are only mounted while the game preloads their contents at boot (sub_406AE0).
bool __fastcall LoadingThread::IsFileInMountedForges(uint64_t ID)
{
	int dataAccess = *(int*)0x04DD9268;

	if (!dataAccess)
	{
		return false;
	}

	int source = Hook::CallClassMethod<int, int, int, uint64_t>(0x00A07C30, dataAccess, Global::GetFastLoadDataStream(), ID);

	return source != -1;
}

int __fastcall LoadingThread::LoadFile(uint64_t ID, bool forceReload)
{
	if (!IsFileInMountedForges(ID))
	{
		Log::WriteLog("LoadingThread: File %llu (0x%016llX) is not in any mounted forge", ID, ID);

		return NULL;
	}

	HandleManager* handleManager = HandleManager::GetInstance();

	HandleContainer* handle = handleManager->CreateReference(ID, 0);

	int loadStream = Global::GetFastLoadDataStream();
	char val = LoadingThread::AddLoadTask(0, loadStream, 0xFFFFFFFF, ID, (int)&handle, 0, 0, 0, forceReload, 0);
	int waitTasks = LoadingThread::GetWaitTasks();

	if (!val)
	{
		return NULL;
	}

	return (int)handle;
}

void* __fastcall LoadingThread::DeleteHandleObject(int* handle)
{
	int* object = (int*)*handle;
	*handle = 0;

	return DeleteObject(object);
}

void* __fastcall LoadingThread::DeleteObject(int* object)
{
	int* vtable = (int*)*object;
	int destructor = *vtable;

	return Hook::CallClassMethod<void*, int*, bool>(destructor, object, false);
}