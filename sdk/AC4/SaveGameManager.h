#pragma once

#include "ACHook.h"

class SaveGameManager {
public:
	static inline SaveGameManager* GetInstance() {
		return *(SaveGameManager**)0x2abeae4;
	}

	void ScheduleSaveGame(int, int, int);
	void SetEnabled(bool enabled) {
		*(bool*)(((char*)GetInstance()) + 0xAF) = enabled;
	}
};

class SaveGameDataManager {
public:
	static inline SaveGameDataManager* GetInstance() {
		return *(SaveGameDataManager**)0x04e38128;
	}

	void SetUseFreeRoamHistoryPortal(bool enabled) {
		if (enabled) {
			*(((char*)GetInstance()) + 0x11EC) |= 0x2;
		}
		else {
			*(((char*)GetInstance()) + 0x11EC) &= ~0x2;
		}

	}
};
