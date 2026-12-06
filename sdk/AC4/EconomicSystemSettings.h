#pragma once

#include "Global.h"

class EconomicSystemSettings : ManagedObject
{
public:
	inline static EconomicSystemSettings* GetInstance()
	{
		return *(EconomicSystemSettings**)0x04E3C820;
	}

	void __fastcall GetInventoryItemSettingsFromRepositoryByCategory(int category, uint64_t* arrayPtr);
};