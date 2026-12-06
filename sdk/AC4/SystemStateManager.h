#pragma once

#include "Global.h"

class SystemStateManager
{
public:
	inline static SystemStateManager* GetInstance()
	{
		return (SystemStateManager*)0x02ABE524;
	}

	void __thiscall PauseEngine(bool pause);
	void setIsInNonInteractiveMode(bool mode) {
		char* pSystemManager = (char*)GetInstance();
		pSystemManager[0xC] = mode;
		if (!mode) {
			pSystemManager[0x89] = 1; // m_JustLeavedTitleScreen
		}
	}
};