#pragma once

#include "../../Global.h"
#include "UniverseComponent.h"

class SceneManager : public MandatoryUniverseComponent
{
public:
	SmallArray<void*> m_LoadedScenes;
	SmallArray<Handle> m_SceneSpawners;
	bool m_InCinematic;

	inline static SceneManager* GetInstance()
	{
		return *(SceneManager**)0x2AC0BA4;
	}
};