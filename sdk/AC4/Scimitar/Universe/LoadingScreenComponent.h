#pragma once

#include "../../Global.h"
#include "UniverseComponent.h"

class LoadingScreenComponent : public MandatoryUniverseComponent
{
public:
	inline static LoadingScreenComponent* GetInstance()
	{
		return *(LoadingScreenComponent**)0x2AC2680;
	}

	void StartWorldLoading(HandleContainer** world, HandleContainer** portal, HandleContainer** profile, int numberOfFramesToDelay);
};