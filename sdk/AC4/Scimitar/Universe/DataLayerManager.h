#pragma once

#include "../../Global.h"
#include "../../HandleManager.h"
#include "../DataLayer.h"
#include "UniverseComponent.h"

class DataLayerManager : MandatoryUniverseComponent
{
public:
	SmallArray<Reference> m_LayerGroups;
	DataLayerStates m_DataLayerStates;
	WORD m_NumberOfLayers;
	AdaptiveLock m_Lock;

	inline static DataLayerManager* GetInstance()
	{
		return (DataLayerManager*)(*(int*)0x02AC1E08);
	}

	bool __thiscall ToggleLayerState(int* handle, bool state);
	bool __thiscall ToggleLayerStateByID(uint64_t id, bool state);
	bool __thiscall GetLayerState(int* handle);
	bool __thiscall GetLayerStateByID(uint64_t id);
};
