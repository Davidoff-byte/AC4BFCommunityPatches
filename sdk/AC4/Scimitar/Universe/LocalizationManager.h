#pragma once

#include "../../Global.h"
#include "UniverseComponent.h"
#include "../UIButtonTranslation.h"

class LocalizationManager : public MandatoryUniverseComponent
{
public:
	UIButtonTranslation m_ButtonTranslation;
	char padding_0000[96];
	BigArray<void*> m_LocalizedStringPriority;
	SmallArray<void*> m_LocalizationCollections;
	bool m_PrefixStringsWithOasisIDs;
	bool m_UseNewButtonTranslation;
	bool m_LocalizedStringPriorityHasBeenSorted;
	AdaptiveLock m_Lock;
	int m_LoadingRequests;

	inline static LocalizationManager* GetInstance()
	{
		return *(LocalizationManager**)0x2AC2200;
	}
};