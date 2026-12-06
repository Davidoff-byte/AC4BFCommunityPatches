#include "DataLayerManager.h"

bool __thiscall DataLayerManager::ToggleLayerState(int* handle, bool state)
{
	return Hook::CallClassMethod<bool, DataLayerManager*, int*, bool>(0x00606B50, this, handle, state);
}

bool __thiscall DataLayerManager::ToggleLayerStateByID(uint64_t id, bool state)
{
	HandleManager* handleManager = HandleManager::GetInstance();
	int handle = handleManager->FindContainerNoLock(id, 0);

	if (!handle)
	{
		return false;
	}
	
	return this->ToggleLayerState(&handle, state);
}

bool __thiscall DataLayerManager::GetLayerState(int* handle)
{
	return Hook::CallClassMethod<bool, DataLayerManager*, int*>(0x005FAD50, this, handle);
}

bool __thiscall DataLayerManager::GetLayerStateByID(uint64_t id)
{
	HandleManager* handleManager = HandleManager::GetInstance();
	int handle = handleManager->FindContainerNoLock(id, 0);

	if (!handle)
	{
		return false;
	}

	return this->GetLayerState(&handle);
}